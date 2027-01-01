// Board pose equations adapted from skate-3-rust-engine's GPL-3.0 source,
// crates/skate-core/src/physics/skeleton_output/board.rs, (c) its contributors.
#include "skate3/render/visual_map.hpp"
#include <algorithm>
#include <cctype>
#include <iterator>
#include <numeric>
#include <stdexcept>
#include <cmath>
#include <cstring>
#include <bit>
#include <fstream>
#include <unordered_map>
#include <xmmintrin.h>

namespace skate3::render {

bool retail_material_culls_back(std::string_view name) {
    // RECOVERED (research/CULLING.md): the Attribulator collections whose `effect` (VLT data, parents resolved) selects, in its generated
    // SetTechnique for technique "default", pass 0, the rasterizer state 830782E0 (Xenos cullmode 5, culls CW). Every other material
    // draws two-sided in TU3 (tree / treeanimate / vertexanimate / trafficlight_* / environmentparkalphatest / alphatestdynamicobject /
    // glare / godray use 830782DC, cullmode 4) or has no recovered effect (model_default), and stays unculled.
    static constexpr std::string_view culled[] = {
        "advertisement.default", "basic.default", "building.ceilinglocal", "building.default", "building.interiorcube",
        "defaultenvironment.default", "defaultenvironment.transparent", "dynamicobject.default",
        "environment.decal", "environment.decal2", "environment.decal_simple", "environment.decal_tileable",
        "environment.decal_tileable_simple", "environment.default", "environment.reflective", "environment.reflective_simple",
        "environment.reflective_trans", "environment.transparent", "environmentpark.decal", "environmentpark.diffuse",
        "environmentsimple.alphatest", "environmentsimple.background", "environmentsimple.default", "environmentsimple.diffuse",
        "godray.spotlight", "incandescent.backlit", "incandescent.backlituvscroll", "incandescent.default",
        "incandescent.transparent", "incandescent.videoscreen", "ocean.default", "ocean.reflection", "proxyworld.default",
        "terrain.decal", "terrain.default", "vehicle.default", "vehicle.light", "vehicle.lod01",
        "water.alpha", "water.default", "water.flowing", "water.flowingalpha", "water.skatepark", "water.skatepark_alpha"};
    if (name.starts_with("sky.")) return true; // every material_sky collection uses the sky effect (culls CW)
    return std::find(std::begin(culled), std::end(culled), name) != std::end(culled);
}

std::vector<CullRun> cull_runs(const VisualMapData& data, std::uint32_t first, std::uint32_t count) {
    if (std::size_t{first} + count > data.opaque_indices.size() || count % 3) throw std::invalid_argument("Cull runs outside the opaque indices");
    std::vector<CullRun> runs;
    for (std::uint32_t t = first; t < first + count; t += 3) {
        const auto material = data.vertices.at(data.opaque_indices[t]).material;
        const bool cull = material < data.materials.size() && (data.materials[material].flags & visual_material_flags::culls_back);
        if (runs.empty() || runs.back().cull_back != cull) runs.push_back({t, 0, cull});
        runs.back().count += 3;
    }
    return runs;
}

VisualMapData build_visual_map(const assets::SkateMap& map, const assets::SkaterModel* skater) {
    VisualMapData out;
    out.vertices = map.geometry.vertices;
    out.materials.resize(map.materials.size() + (skater ? skater->materials.size() : 0) + 1);
    for (std::size_t i = 0; i < map.materials.size(); ++i) {
        const auto& m = map.materials[i];
        VisualMaterial& v = out.materials[i + 1];
        v = {m.textures[0], m.textures[1], m.alpha_mode, m.alpha_cutoff};
        if (m.host_dynamic_lit) v.flags |= visual_material_flags::dynamic_lit;
        if (!m.retail) continue;
        const auto texture = [&](std::string_view role) {
            const auto* b = m.retail->binding(role);
            return b ? b->texture : 0u;
        };
        v.decal = texture("decal");
        v.normal = texture("normal");
        v.specular = texture("specular");
        if (const auto* d = m.retail->binding("decal"); d && (d->clamp_u || d->clamp_v))
            v.flags |= visual_material_flags::decal_clamp;
        if (m.retail->shader.starts_with("environment.decal")) v.flags |= visual_material_flags::decal_shader;
        if (m.retail->render_flags & 4u) v.flags |= visual_material_flags::two_sided;
        if (retail_material_culls_back(m.retail->shader)) v.flags |= visual_material_flags::culls_back;
        v.family = m.retail->family;
        // REFERENCE state: Skate 2 simple_materials.wgsl foliage_colour; S3 native state pending.
        if(v.family==9u||v.family==10u||m.retail->shader=="environmentsimple.alphatest")v.alpha_cutoff=30.f/255.f;
        if(m.native_world_params){v.reserved[1]=m.native_world_params;v.flags|=visual_material_flags::native_world;if(v.family==40u)v.flags|=128u;if(v.family==9u||v.family==10u)v.flags|=256u;}
        // TU3's UV scroll (scrollincandescent_defaultVS), whichever pixel path draws the material: the same world bank, speeds in words
        // 28 / 29. Without native_world map.frag keeps its diagnostic shading (the flag gates only map.vert's scroll).
        if(m.uv_scroll_params){v.reserved[1]=m.uv_scroll_params;v.flags|=visual_material_flags::uv_scroll;}
        if(m.tree_animation&&m.native_world_params)v.flags|=visual_material_flags::tree_animate; // the bank is the material's native one
        if(m.host_decal2_uv&&!(v.flags&visual_material_flags::colorize))v.flags|=visual_material_flags::decal2_uv; // map.vert unpacks the halves
        if (v.family == 0 && m.retail->shader == "environment.transparent") v.family = 16;
        // Only complete height = 6 x width strips become cubes; a legacy single
        // face is never repeated into a fake cube. Shared cubes are bound once.
        if (const auto* e = m.retail->binding("environment"); (v.family == 13 || v.family == 5 || v.family == 6 || v.family == 30 || v.family == 33) && e && e->texture &&
                                                               e->texture <= map.textures.size()) {
            const auto& t = map.textures[e->texture - 1];
            if (t.width && t.height == t.width * 6) {
                auto& cubes = out.environment_textures;
                auto found = std::find(cubes.begin(), cubes.end(), e->texture);
                if (found == cubes.end()) found = cubes.insert(cubes.end(), e->texture);
                v.environment = static_cast<std::uint32_t>(found - cubes.begin() + 1);
            }
        }
    }
    const auto& indices = map.geometry.indices;
    // Opaque map triangles TU3 culls come first, then the two-sided ones, each in source order, so the map's opaque range is two cull
    // runs instead of one per material change (University: 1701). Opaque visibility is decided by the depth test; the source order is
    // the converted file's mesh order, not TU3's sort-key order, so nothing original is lost.
    std::vector<std::uint32_t> two_sided_opaque;
    out.source_triangle_slot.resize(indices.size() / 3);
    constexpr std::uint32_t two_sided_tag = 1u << 30, blend_tag = 2u << 30;
    for (std::size_t t = 0; t + 2 < indices.size(); t += 3) {
        // The reader guarantees all three corners share one material.
        const auto& material = out.materials[map.geometry.vertices[indices[t]].material];
        auto& target = material.alpha_mode == 2 ? out.blend_indices
                     : (material.flags & visual_material_flags::culls_back) ? out.opaque_indices : two_sided_opaque;
        const std::uint32_t tag = &target == &out.blend_indices ? blend_tag : &target == &two_sided_opaque ? two_sided_tag : 0u;
        out.source_triangle_slot[t / 3] = tag | static_cast<std::uint32_t>(target.size() / 3);
        target.insert(target.end(), {indices[t], indices[t + 1], indices[t + 2]});
    }
    // The two-sided triangles follow the culled ones in the opaque list.
    const std::uint32_t culled_triangles = static_cast<std::uint32_t>(out.opaque_indices.size() / 3);
    for (auto& slot : out.source_triangle_slot)
        if ((slot >> 30) == 1u) slot = (slot & (two_sided_tag - 1u)) + culled_triangles;
    out.opaque_indices.insert(out.opaque_indices.end(), two_sided_opaque.begin(), two_sided_opaque.end());
    out.map_opaque_count = static_cast<std::uint32_t>(out.opaque_indices.size());
    out.map_blend_count = static_cast<std::uint32_t>(out.blend_indices.size());
    if (map.unmerged_geometry) out.park_vertex_first = static_cast<std::uint32_t>((*map.unmerged_geometry)[0]);
    for (const auto& v : map.geometry.vertices) out.bounds.include({v.position[0], v.position[1], v.position[2]});
    if (skater) {
        const std::uint32_t vertex_base = static_cast<std::uint32_t>(out.vertices.size());
        out.model_vertex_first = vertex_base;
        out.model_vertex_count = static_cast<std::uint32_t>(skater->vertices.size());
        const std::uint32_t material_base = static_cast<std::uint32_t>(map.materials.size());
        const std::uint32_t texture_base = static_cast<std::uint32_t>(map.textures.size());
        for (std::size_t i = 0; i < skater->materials.size(); ++i) {
            const auto& source = skater->materials[i];
            VisualMaterial material{};
            material.albedo = source.albedo ? texture_base + source.albedo : 0;
            material.alpha_mode = source.alpha_mode;
            material.alpha_cutoff = source.alpha_cutoff;
            material.normal = source.normal ? texture_base + source.normal : 0;
            material.specular = source.specular ? texture_base + source.specular : 0;
            material.reserved[0] = source.params ? texture_base + source.params : 0; // character parameter strip
            material.reserved[1] = source.native_params ? texture_base + source.native_params : 0;
            if (source.dynamic_lit) material.flags |= visual_material_flags::dynamic_lit;
            if (source.native_frame) material.flags |= visual_material_flags::native_frame;
            if (source.blend_depth_write) material.flags |= visual_material_flags::blend_depth_write;
            if (source.hair_passes) {
                material.flags |= visual_material_flags::hair_passes;
                material.alpha_mode = 2;
            }
            // RECOVERED (research/CULLING.md): every Create-A-Skater / board effect (the character.* collections: cac_*, cacstamp_*,
            // character_skin, defaultcharacter*) culls back faces in its default technique. Hair keeps its own two-pass route and
            // any other hair stays two-sided (the hair effects' pass 0 culls front faces). Bundles not named after the retail CAS slots
            // ("Retail_<slot>": living-world pedestrians and vehicles) stay unculled: their recipe material -> collection mapping is
            // not recovered (the pedestrians' livingworld_stamp effect is unculled in TU3).
            if (!source.hair_passes && source.name.starts_with("Retail_") && source.name.find("Hair") == std::string::npos)
                material.flags |= visual_material_flags::culls_back;
            out.materials[material_base + static_cast<std::uint32_t>(i) + 1] = material;
        }
        out.vertices.reserve(out.vertices.size() + skater->vertices.size());
        for (auto vertex : skater->vertices) {
            vertex.material += material_base;
            out.bounds.include({vertex.position[0], vertex.position[1], vertex.position[2]});
            out.vertices.push_back(vertex);
        }
        out.actor_opaque_first = static_cast<std::uint32_t>(out.opaque_indices.size());
        std::vector<std::uint32_t> board_opaque, board_blend, hat_opaque, hat_blend, depth_blend;
        // Where each skater-model triangle goes (list, position in it), resolved to its index position in the uploaded buffer below.
        enum : std::uint8_t { list_opaque, list_hat_opaque, list_board_opaque, list_blend, list_hat_blend, list_board_blend, list_hair, list_depth_blend };
        std::vector<std::pair<std::uint8_t, std::uint32_t>> placed;
        placed.reserve(skater->indices.size() / 3);
        for (std::size_t t = 0; t + 2 < skater->indices.size(); t += 3) {
            const auto i0 = skater->indices[t], i1 = skater->indices[t + 1], i2 = skater->indices[t + 2];
            const auto source_material = skater->vertices[i0].material;
            const auto material = source_material + material_base;
            const bool is_board = source_material > 0 &&
                skater->materials[source_material - 1].name.starts_with("Retail_Skate");
            const bool is_hat = source_material > 0 && skater->materials[source_material - 1].name == "Retail_Hat";
            auto& target = (out.materials[material].flags & visual_material_flags::hair_passes) ? out.hair_indices : out.materials[material].alpha_mode == 2
                ? (is_board ? board_blend : is_hat ? hat_blend
                   : (out.materials[material].flags & visual_material_flags::blend_depth_write) ? depth_blend : out.blend_indices)
                : (is_board ? board_opaque : is_hat ? hat_opaque : out.opaque_indices);
            const std::uint8_t list = &target == &out.hair_indices ? list_hair : &target == &depth_blend ? list_depth_blend : &target == &board_blend ? list_board_blend
                : &target == &hat_blend ? list_hat_blend : &target == &out.blend_indices ? list_blend : &target == &board_opaque ? list_board_opaque
                : &target == &hat_opaque ? list_hat_opaque : list_opaque;
            placed.emplace_back(list, static_cast<std::uint32_t>(target.size()));
            target.insert(target.end(), {vertex_base + i0, vertex_base + i1, vertex_base + i2});
        }
        // The depth-writing blends (cac_alpha) lead the actor blend range, right after the map's blends.
        out.blend_indices.insert(out.blend_indices.begin() + out.map_blend_count, depth_blend.begin(), depth_blend.end());
        out.actor_blend_depth_count = static_cast<std::uint32_t>(depth_blend.size());
        const std::uint32_t opaque_before_hats = static_cast<std::uint32_t>(out.opaque_indices.size());
        const std::uint32_t blend_before_hats = static_cast<std::uint32_t>(out.blend_indices.size());
        out.actor_opaque_caster_count = static_cast<std::uint32_t>(out.opaque_indices.size()) - out.actor_opaque_first;
        out.opaque_indices.insert(out.opaque_indices.end(), hat_opaque.begin(), hat_opaque.end());
        out.actor_blend_caster_count = static_cast<std::uint32_t>(out.blend_indices.size()) - out.map_blend_count;
        out.blend_indices.insert(out.blend_indices.end(), hat_blend.begin(), hat_blend.end());
        out.actor_opaque_count = static_cast<std::uint32_t>(out.opaque_indices.size()) - out.actor_opaque_first;
        out.board_opaque_first = static_cast<std::uint32_t>(out.opaque_indices.size());
        out.opaque_indices.insert(out.opaque_indices.end(), board_opaque.begin(), board_opaque.end());
        out.board_opaque_count = static_cast<std::uint32_t>(board_opaque.size());
        out.actor_blend_first = static_cast<std::uint32_t>(out.opaque_indices.size() + out.map_blend_count);
        out.actor_blend_count = static_cast<std::uint32_t>(out.blend_indices.size()) - out.map_blend_count;
        out.board_blend_first = static_cast<std::uint32_t>(out.opaque_indices.size() + out.blend_indices.size());
        out.blend_indices.insert(out.blend_indices.end(), board_blend.begin(), board_blend.end());
        out.board_blend_count = static_cast<std::uint32_t>(board_blend.size());
        out.actor_hair_first=static_cast<std::uint32_t>(out.opaque_indices.size()+out.blend_indices.size());
        out.actor_hair_count=static_cast<std::uint32_t>(out.hair_indices.size());
        // The uploaded order: opaque (map, actors, hats, board), blended (map, actors, hats, board), hair.
        const std::uint32_t opaque_size = static_cast<std::uint32_t>(out.opaque_indices.size());
        const std::uint32_t blend_size = static_cast<std::uint32_t>(out.blend_indices.size());
        out.skater_triangle_position.reserve(placed.size());
        for (const auto& [list, at] : placed) {
            std::uint32_t position = at;
            switch (list) {
            case list_opaque: break;
            case list_hat_opaque: position += opaque_before_hats; break;
            case list_board_opaque: position += out.board_opaque_first; break;
            case list_blend: position += opaque_size + out.actor_blend_depth_count; break;
            case list_depth_blend: position += opaque_size + out.map_blend_count; break;
            case list_hat_blend: position += opaque_size + blend_before_hats; break;
            case list_board_blend: position += out.board_blend_first; break;
            default: position += opaque_size + blend_size; break;
            }
            out.skater_triangle_position.push_back(position);
        }
    }
    return out;
}

namespace {
// camera.cpp's transform(m, v) with the four matrix rows in the four SSE lanes: each lane computes
// ((m[row] * v0 + m[4 + row] * v1) + m[8 + row] * v2) + m[12 + row] * v3, the same IEEE single operations in the same order (no FMA),
// so every component is bit-identical to the scalar function (research/PERFORMANCE.md).
inline __m128 transform4(const float* m, float x, float y, float z, float w) {
    __m128 r = _mm_mul_ps(_mm_loadu_ps(m), _mm_set1_ps(x));
    r = _mm_add_ps(r, _mm_mul_ps(_mm_loadu_ps(m + 4), _mm_set1_ps(y)));
    r = _mm_add_ps(r, _mm_mul_ps(_mm_loadu_ps(m + 8), _mm_set1_ps(z)));
    return _mm_add_ps(r, _mm_mul_ps(_mm_loadu_ps(m + 12), _mm_set1_ps(w)));
}
// std::lround for the tangent quantisation (|x| <= 127 here): x - trunc(x) is exact below 2^22, so rounding half away from zero on it
// is lround's result; anything else (NaN, huge) takes std::lround itself.
inline long lround_exact(float x) {
    if (!(std::fabs(x) < 4194304.f)) return std::lround(x);
    const int t = static_cast<int>(x);
    const float d = x - static_cast<float>(t);
    return d >= 0.5f ? t + 1 : d <= -0.5f ? t - 1 : t;
}
} // namespace

void skin_rigid_vertices_into(const assets::SkaterModel& model, std::span<const Mat4> poses, std::span<assets::SkateVertex> out) {
    skin_rigid_vertices_range(model, poses, out, 0, out.size());
}
void skin_rigid_vertices_range(const assets::SkaterModel& model, std::span<const Mat4> poses, std::span<assets::SkateVertex> out,
                               std::size_t first, std::size_t count) {
    if(model.board_rig && model.skin){skin_character_vertices_range(model,poses,out,first,count);return;}
    if (model.rigid_bodies.size() != model.vertices.size())
        throw std::invalid_argument("Rigid vertex ownership count differs from geometry");
    if (out.size() != model.vertices.size()) throw std::invalid_argument("Rigid skinning output size differs from geometry");
    const std::size_t end = std::min(out.size(), first + std::min(count, out.size()));
    for (std::size_t i = first; i < end; ++i) {
        const auto owner = model.rigid_bodies[i];
        if (owner >= poses.size()) throw std::invalid_argument("Missing rigid vertex pose");
        auto& v = out[i];
        v = model.vertices[i];
        const float* m = poses[owner].data();
        alignas(16) float position[4], normal[4];
        _mm_store_ps(position, transform4(m, v.position[0], v.position[1], v.position[2], 1.f));
        // S3SKTR07: the normal slot holds authored T; both T and B are plain
        // directions (no renormalization, no SNORM quantization).
        _mm_store_ps(normal, transform4(m, v.normal[0], v.normal[1], v.normal[2], 0.f));
        for (unsigned a = 0; a < 3; ++a) { v.position[a] = position[a]; v.normal[a] = normal[a]; }
        if (model.native_frames) {
            float bz;
            std::memcpy(&bz, v.tangent_frame, sizeof bz);
            alignas(16) float binormal[4];
            _mm_store_ps(binormal, transform4(m, v.decal_uv[0], v.decal_uv[1], bz, 0.f));
            v.decal_uv[0] = binormal[0]; v.decal_uv[1] = binormal[1];
            std::memcpy(v.tangent_frame, &binormal[2], sizeof(float));
            continue;
        }
        alignas(16) float tangent[4];
        _mm_store_ps(tangent, transform4(m, v.tangent_frame[0] / 127.f, v.tangent_frame[1] / 127.f, v.tangent_frame[2] / 127.f, 0.f));
        for (unsigned a = 0; a < 3; ++a)
            v.tangent_frame[a] = static_cast<std::int8_t>(lround_exact(std::clamp(tangent[a], -1.f, 1.f) * 127.f));
    }
}

std::vector<assets::SkateVertex> skin_rigid_vertices(const assets::SkaterModel& model, std::span<const Mat4> poses) {
    if(model.board_rig && model.skin)return skin_character_vertices(model,poses);
    if (model.rigid_bodies.size() != model.vertices.size())
        throw std::invalid_argument("Rigid vertex ownership count differs from geometry");
    std::vector<assets::SkateVertex> result(model.vertices.size());
    skin_rigid_vertices_into(model, poses, result);
    return result;
}

void skin_character_vertices_into(const assets::SkaterModel& model, std::span<const Mat4> joints, std::span<assets::SkateVertex> out,
                                  float hand_curl_radians) {
    skin_character_vertices_range(model, joints, out, 0, out.size(), hand_curl_radians);
}
void skin_character_vertices_range(const assets::SkaterModel& model, std::span<const Mat4> joints, std::span<assets::SkateVertex> out,
                                   std::size_t first, std::size_t count, float hand_curl_radians) {
    if (!model.skin || model.skin->joints.size() != model.vertices.size())
        throw std::invalid_argument("Character skin count differs from geometry");
    if (joints.size() != model.skin->joint_names.size()) throw std::invalid_argument("Missing character joint pose");
    if (!std::isfinite(hand_curl_radians)) throw std::invalid_argument("Character hand curl is not finite");
    if (out.size() != model.vertices.size()) throw std::invalid_argument("Character skinning output size differs from geometry");
    // HOST presentation fallback (deck viewer --host-hands): the old relaxed curl.
    // The retail finger animation (SkaterLeftHand / SkaterRightHand banks driven by
    // the body clips' blend-pose streams) is the default; this bends the lower,
    // hand-dominated part of the authored mesh instead. Joints below a hand joint
    // (S3SKTR06 finger joints) count as that hand, so the old look survives on the
    // retail skin. A zero curl is exactly the plain linear skinning path. The
    // mirrored signs curl both hands inward.
    struct Hand { int joint{-1}; float minimum_y{}, maximum_y{}; bool found{}; float sign{}; };
    std::array<Hand,2> hands{{{-1,0,0,false,1.f},{-1,0,0,false,-1.f}}}; // right, left
    const bool curl = hand_curl_radians != 0.f;
    const auto same=[](std::string_view a,std::string_view b){
        if(a.size()!=b.size())return false;
        for(std::size_t i=0;i<a.size();++i)
            if(std::toupper(static_cast<unsigned char>(a[i]))!=std::toupper(static_cast<unsigned char>(b[i])))return false;
        return true;
    };
    if(curl)for(std::size_t j=0;j<model.skin->joint_names.size();++j){ // the hands are only read by the curl
        if(same(model.skin->joint_names[j],"RIGHTHAND"))hands[0].joint=static_cast<int>(j);
        if(same(model.skin->joint_names[j],"LEFTHAND"))hands[1].joint=static_cast<int>(j);
    }
    std::vector<int> hand_of(curl?model.skin->joint_names.size():0,-1); // 0 right, 1 left
    const auto parent_of=[&](int joint){const auto j=static_cast<std::size_t>(joint);return j<model.skin->joint_parents.size()?model.skin->joint_parents[j]:-1;};
    for(std::size_t j=0;j<hand_of.size();++j)
        for(int a=static_cast<int>(j),steps=0;a>=0&&steps<=static_cast<int>(hand_of.size());a=parent_of(a),++steps){
            if(a==hands[0].joint){hand_of[j]=0;break;}
            if(a==hands[1].joint){hand_of[j]=1;break;}
        }
    const auto hand_weight=[&](std::size_t vertex,int side){float w=0.f;for(unsigned k=0;k<4;++k){const auto joint=model.skin->joints[vertex][k];
        if(joint<hand_of.size()&&hand_of[joint]==side)w+=model.skin->weights[vertex][k];}return w;};
    if(curl)for(int side=0;side<2;++side)if(auto& hand=hands[static_cast<std::size_t>(side)];hand.joint>=0){
        for(std::size_t i=0;i<model.vertices.size();++i){
            if(hand_weight(i,side)<=.5f)continue;
            const float y=model.vertices[i].position[1];
            if(!hand.found){hand.minimum_y=hand.maximum_y=y;hand.found=true;}
            else{hand.minimum_y=std::min(hand.minimum_y,y);hand.maximum_y=std::max(hand.maximum_y,y);}
        }
    }
    const auto& skin_joints = model.skin->joints;
    const auto& skin_weights = model.skin->weights;
    const std::size_t end = std::min(out.size(), first + std::min(count, out.size()));
    for (std::size_t i = first; i < end; ++i) {
        auto& v = out[i];
        v = model.vertices[i];
        std::array<float,3> source_position{v.position[0],v.position[1],v.position[2]};
        std::array<float,3> source_normal{v.normal[0],v.normal[1],v.normal[2]};
        float authored_bz=0.f;if(model.native_frames)std::memcpy(&authored_bz,v.tangent_frame,sizeof authored_bz);
        std::array<float,3> source_tangent=model.native_frames
            ?std::array<float,3>{v.decal_uv[0],v.decal_uv[1],authored_bz}
            :std::array<float,3>{v.tangent_frame[0]/127.f,v.tangent_frame[1]/127.f,v.tangent_frame[2]/127.f};
        if(curl)for(int side=0;side<2;++side)if(const auto& hand=hands[static_cast<std::size_t>(side)];hand.found&&hand.maximum_y>hand.minimum_y){
            if(hand_weight(i,side)<=.5f)continue;
            const float hinge=std::lerp(hand.minimum_y,hand.maximum_y,.55f);
            if(source_position[1]>=hinge)continue;
            float t=std::clamp((hinge-source_position[1])/(hinge-hand.minimum_y),0.f,1.f);t=t*t*(3.f-2.f*t);
            const float angle=hand.sign*hand_curl_radians*t,c=std::cos(angle),s=std::sin(angle),dy=source_position[1]-hinge;
            source_position[0]-=s*dy;source_position[1]=hinge+c*dy;
            const auto rotate=[&](std::array<float,3>& q){const float x=q[0],y=q[1];q[0]=c*x-s*y;q[1]=s*x+c*y;};
            rotate(source_normal);rotate(source_tangent);
            break;
        }
        // p / n / tg += w * transform(joint, source): lanes 0..2 are the components (lane 3 unused), starting at +0 like the scalar sums.
        __m128 p = _mm_setzero_ps(), n = _mm_setzero_ps(), tgv = _mm_setzero_ps();
        for (unsigned k = 0; k < 4; ++k) {
            const float w = skin_weights[i][k];
            if (w == 0.f) continue;
            const float* m = joints[skin_joints[i][k]].data();
            const __m128 weight = _mm_set1_ps(w);
            p = _mm_add_ps(p, _mm_mul_ps(weight, transform4(m, source_position[0], source_position[1], source_position[2], 1.f)));
            n = _mm_add_ps(n, _mm_mul_ps(weight, transform4(m, source_normal[0], source_normal[1], source_normal[2], 0.f)));
            tgv = _mm_add_ps(tgv, _mm_mul_ps(weight, transform4(m, source_tangent[0], source_tangent[1], source_tangent[2], 0.f)));
        }
        alignas(16) float pp[4], nn[4], tg[4];
        _mm_store_ps(pp, p);
        _mm_store_ps(nn, n);
        _mm_store_ps(tg, tgv);
        const float length = std::sqrt(nn[0] * nn[0] + nn[1] * nn[1] + nn[2] * nn[2]);
        const float tlength = std::sqrt(tg[0] * tg[0] + tg[1] * tg[1] + tg[2] * tg[2]);
        for (unsigned c = 0; c < 3; ++c) {
            v.position[c] = pp[c]; v.normal[c] = model.native_frames ? nn[c] : length > 0.f ? nn[c] / length : v.normal[c];
            if (!model.native_frames && tlength > 0.f) v.tangent_frame[c] = static_cast<std::int8_t>(lround_exact(tg[c] / tlength * 127.f));
        }
        if(model.native_frames){v.decal_uv[0]=tg[0];v.decal_uv[1]=tg[1];std::memcpy(v.tangent_frame,&tg[2],sizeof(float));}
    }
}

std::vector<assets::SkateVertex> skin_character_vertices(const assets::SkaterModel& model, std::span<const Mat4> joints,
                                                         float hand_curl_radians) {
    if (!model.skin || model.skin->joints.size() != model.vertices.size())
        throw std::invalid_argument("Character skin count differs from geometry");
    std::vector<assets::SkateVertex> result(model.vertices.size());
    skin_character_vertices_into(model, joints, result, hand_curl_radians);
    return result;
}

namespace {
Vec3 column(const Mat4& m, unsigned c) { return {m[c*4],m[c*4+1],m[c*4+2]}; }
Mat4 inverse_rigid(const Mat4& m) {
    Mat4 out{1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    for(unsigned r=0;r<3;++r) {
        for(unsigned c=0;c<3;++c) out[c*4+r]=m[r*4+c];
        out[12+r]=-dot(column(m,r),column(m,3));
    }
    return out;
}
Vec3 inverse_direction(const Mat4& m, Vec3 v) { return {dot(column(m,0),v),dot(column(m,1),v),dot(column(m,2),v)}; }
Mat4 rotation_x(float angle) {
    const auto s=std::sin(angle), c=std::cos(angle);
    return {1,0,0,0, 0,c,s,0, 0,-s,c,0, 0,0,0,1};
}
float signed_board_angle(Vec3 a,Vec3 b,Vec3 axis) {
    // 8296EC98 guard and signed 0..2pi result. Presentation host sqrt/acos.
    const float aa=dot(a,a),bb=dot(b,b);
    if(!(aa>.0001f&&bb>.0001f))return 0.f;
    a=a*(1.f/std::sqrt(aa));b=b*(1.f/std::sqrt(bb));
    const float angle=std::acos(std::clamp(dot(a,b),-1.f,1.f));
    return dot(cross(a,b),axis)<0.f?6.2831854820251465f-angle:angle;
}
float wrap_board_angle(float angle) {
    float fraction=angle*.15915493667125702f;fraction-=std::floor(fraction);
    return (fraction-(fraction>.5f?1.f:0.f))*6.2831854820251465f;
}
}

std::array<Mat4,7> board_skin_poses(const assets::SkaterModel::BoardRig& rig,
    const std::array<Mat4,7>& bodies,const std::array<Mat4,2>& truck_frames,
    float rest_height,std::array<float,2> steering,float wobble_tilt,float wobble_squish,bool at_rest) {
    // Recovered worker graph, adapted from unchanged Rust skeleton_output/board.rs.
    // Render-only host float policy, not a new native numerical kernel.
    std::array<Mat4,7> global, output;
    const auto& deck=bodies[6];
    global[6]=multiply(deck,rig.bind[6]);
    const std::array<Mat4,2> frames{multiply(truck_frames[0],rotation_x(-steering[0])),
                                    multiply(truck_frames[1],rotation_x(steering[1]))};
    const std::array<Vec3,2> axles{column(bodies[0],3)-column(bodies[1],3),column(bodies[3],3)-column(bodies[2],3)};
    for(unsigned end=0;end<2;++end) {
        Vec3 axle=axles[end];const float len=length(axle);
        axle=inverse_direction(deck,len>1.e-6f?axle*(1.f/len):Vec3{});
        if(dot(axle,axle)<.5f)axle=column(frames[end],2)*(end?-1.f:1.f);
        // Native 82DB9C60 / 82DB9E00 use opposite wheel subtraction order,
        // so BOTH solved axle directions compare with -X. The rear constructor
        // sphere positions do not define this reference: joints exchange their
        // geometric sides as the initial assembly settles.
        const float angle=at_rest?0.f:wrap_board_angle(signed_board_angle(axle,{-1,0,0},column(frames[end],0)));
        const float wobble=wobble_tilt*rig.settings[2];
        const float tilt=std::clamp(-rig.settings[0]*angle+(end?-wobble:wobble),-rig.settings[1],rig.settings[1]);
        const float h0=inverse_direction(deck,column(bodies[end*2],3)-column(deck,3)).y;
        const float h1=inverse_direction(deck,column(bodies[end*2+1],3)-column(deck,3)).y;
        float compression=(h0+h1)*.5f-rest_height;
        if(compression<.001f||at_rest)compression=0.f; // native 0x3A83126F
        const float displacement=std::clamp(compression-wobble_squish,0.f,rig.settings[3]);
        auto local=multiply(inverse_rigid(rig.bind[6]),rig.bind[4+end]);
        local=multiply(local,rotation_x(tilt));local[13]+=displacement;
        global[4+end]=multiply(global[6],local);
    }
    for(unsigned owner=0;owner<4;++owner) {
        const unsigned end=owner/2, truck=4+end, physical=owner^1u;
        const Vec3 up=inverse_direction(bodies[truck],column(bodies[physical],1));
        const float angle=signed_board_angle(up,{0,1,0},{0,0,1});
        const float spin=end?-angle:angle; // the back truck faces the other way: 82DB9B9C / 82DB9C24 change the sign for its two wheels
        auto local=multiply(inverse_rigid(rig.bind[truck]),rig.bind[owner]);
        local=multiply(local,rotation_x(spin));
        global[owner]=multiply(global[truck],local);
    }
    for(unsigned i=0;i<7;++i)output[i]=multiply(global[i],inverse_rigid(rig.bind[i]));
    return output;
}

std::vector<BlendTriangle> build_blend_triangles(const VisualMapData& data) {
    std::vector<BlendTriangle> out;
    out.reserve(data.map_blend_count / 3);
    for (std::size_t i = 0; i + 2 < data.map_blend_count; i += 3) {
        BlendTriangle t{{data.blend_indices[i], data.blend_indices[i + 1], data.blend_indices[i + 2]}, {}};
        for (const auto index : t.indices) {
            const auto& p = data.vertices[index].position;
            t.centre.x += p[0] / 3.f, t.centre.y += p[1] / 3.f, t.centre.z += p[2] / 3.f;
        }
        for (const auto index : t.indices) {
            const auto& p = data.vertices[index].position;
            t.reach = std::max(t.reach, length(Vec3{p[0] - t.centre.x, p[1] - t.centre.y, p[2] - t.centre.z}));
        }
        out.push_back(t);
    }
    return out;
}

std::vector<std::uint32_t> sort_blend_triangles(std::span<const BlendTriangle> triangles, const std::array<float, 16>& vp,
                                                std::size_t* behind, float skater_w) {
    std::vector<std::size_t> order(triangles.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    // Clip-space w of the centre (column-major view-projection, row 3).
    const auto depth = [&](std::size_t i) {
        const Vec3 p = triangles[i].centre;
        return vp[3] * p.x + vp[7] * p.y + vp[11] * p.z + vp[15];
    };
    std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return depth(a) > depth(b); });
    const auto front = std::stable_partition(order.begin(), order.end(), [&](std::size_t i) { return depth(i) + triangles[i].reach >= skater_w; });
    if (behind) *behind = 3 * static_cast<std::size_t>(front - order.begin());
    std::vector<std::uint32_t> out;
    out.reserve(triangles.size() * 3);
    for (const auto i : order) out.insert(out.end(), triangles[i].indices.begin(), triangles[i].indices.end());
    return out;
}

namespace {
// {"asset_id": "0x648ABCD613B4F2FA", "mesh_index": 3, ...} (map_writer.py provenance_json): the two fields, nullopt if absent.
std::optional<std::pair<std::uint64_t, std::uint32_t>> provenance_mesh(std::string_view json) {
    const auto field = [&](std::string_view name) -> std::optional<std::string_view> {
        const auto key = json.find(name);
        if (key == std::string_view::npos) return std::nullopt;
        auto at = json.find(':', key + name.size());
        if (at == std::string_view::npos) return std::nullopt;
        ++at;
        while (at < json.size() && (json[at] == ' ' || json[at] == '"')) ++at;
        auto end = at;
        while (end < json.size() && json[end] != '"' && json[end] != ',' && json[end] != '}' && json[end] != ' ') ++end;
        return json.substr(at, end - at);
    };
    const auto id = field("\"asset_id\""), mesh = field("\"mesh_index\"");
    if (!id || !mesh || id->empty() || mesh->empty()) return std::nullopt;
    try {
        return std::pair{static_cast<std::uint64_t>(std::stoull(std::string(*id), nullptr, 0)),
                         static_cast<std::uint32_t>(std::stoul(std::string(*mesh), nullptr, 10))};
    } catch (const std::exception&) { return std::nullopt; }
}
struct PairHash {
    std::size_t operator()(const std::pair<std::uint64_t, std::uint32_t>& k) const { return std::hash<std::uint64_t>{}(k.first * 1315423911u ^ k.second); }
};
} // namespace

MapCullData map_cull_from_world(const assets::SkateMap& map, const assets::WorldCullData& world) {
    MapCullData out;
    // Each material's triangle run in source order: first triangle, count; split runs are unusable.
    struct Run { std::uint32_t first = 0, count = 0, last = 0; bool split = false; };
    std::vector<Run> runs(map.materials.size() + 1);
    const auto& indices = map.geometry.indices;
    for (std::uint32_t t = 0; std::size_t{t} * 3 + 2 < indices.size(); ++t) {
        const auto m = map.geometry.vertices[indices[std::size_t{t} * 3]].material;
        if (m >= runs.size()) continue;
        Run& r = runs[m];
        if (!r.count) r.first = t;
        else if (r.last + 1 != t) r.split = true;
        r.last = t;
        ++r.count;
    }
    std::unordered_map<std::pair<std::uint64_t, std::uint32_t>, std::uint32_t, PairHash> material_of;
    for (std::size_t i = 0; i < map.materials.size(); ++i)
        if (map.materials[i].retail)
            if (const auto key = provenance_mesh(map.materials[i].retail->provenance_json)) material_of.emplace(*key, static_cast<std::uint32_t>(i + 1));
    for (const auto& mesh : world.meshes) {
        const auto it = material_of.find({mesh.asset_id, mesh.mesh_index});
        const Run* run = it != material_of.end() ? &runs[it->second] : nullptr;
        if (!run || !run->count || run->split || std::uint64_t{run->count} * 3 != mesh.converter_indices) {
            out.meshes_unmatched += !mesh.islands.empty() && it != material_of.end();
            continue;
        }
        ++out.meshes_matched;
        for (const auto& island : mesh.islands) {
            const std::uint32_t t0 = island.start_index / 3, t1 = (island.start_index + island.index_count) / 3;
            if (t1 <= t0 || t1 > run->count) continue;
            RetailIsland r;
            r.first_triangle = run->first + t0;
            r.triangle_count = t1 - t0;
            r.model = mesh.model;
            r.area_tested = island.area_tested;
            r.minimum = {island.minimum[0], island.minimum[1], island.minimum[2]};
            r.maximum = {island.maximum[0], island.maximum[1], island.maximum[2]};
            r.area = island.area;
            out.islands.push_back(r);
        }
    }
    std::sort(out.islands.begin(), out.islands.end(), [](const RetailIsland& a, const RetailIsland& b) { return a.first_triangle < b.first_triangle; });
    out.curtains.reserve(world.curtains.size());
    for (const auto& q : world.curtains) {
        CurtainQuad c;
        c.tree = q.tree;
        c.asset = q.asset;
        for (std::size_t v = 0; v < 4; ++v) c.v[v] = {q.v[v][0], q.v[v][1], q.v[v][2]};
        out.curtains.push_back(c);
    }
    return out;
}

namespace {
// The HOST blocks over the stretches of [0, count) indices of `list` that no island took (covered[t / 3]).
void add_host_clusters(const VisualMapData& data, const std::vector<std::uint32_t>& list, std::uint32_t count,
                       const std::vector<bool>& covered, std::vector<DrawCluster>& out) {
    if (data.vertices.empty()) return;
    static_assert(sizeof(assets::SkateVertex) % sizeof(float) == 0);
    constexpr std::size_t stride = sizeof(assets::SkateVertex) / sizeof(float);
    const std::span<const float> positions(&data.vertices.front().position[0], data.vertices.size() * stride);
    const auto material = [&](std::uint32_t t) { return data.vertices[list[t]].material; };
    const auto culls = [&](std::uint32_t t) {
        const auto m = material(t);
        return m < data.materials.size() && (data.materials[m].flags & visual_material_flags::culls_back) != 0;
    };
    for (std::uint32_t t = 0; t < count;) {
        if (covered[t / 3]) { t += 3; continue; }
        std::uint32_t end = t;
        while (end < count && !covered[end / 3]) end += 3;
        auto blocks = host_draw_clusters(positions, stride, list, t, end - t, 256, 32.f, material, culls);
        out.insert(out.end(), blocks.begin(), blocks.end());
        t = end;
    }
}
void finish_clusters(const VisualMapData& data, const std::vector<std::uint32_t>& list, std::vector<DrawCluster>& clusters) {
    for (DrawCluster& c : clusters) {
        const auto m = data.vertices[list[c.first]].material;
        c.never_cull = m < data.materials.size() && data.materials[m].family == 40u;
    }
    std::sort(clusters.begin(), clusters.end(), [](const DrawCluster& a, const DrawCluster& b) { return a.first < b.first; });
}
} // namespace

std::uint32_t attach_island_clusters(VisualMapData& data, std::span<const RetailIsland> islands) {
    data.opaque_clusters.clear();
    data.blend_clusters.clear();
    std::vector<bool> opaque_covered(data.map_opaque_count / 3), blend_covered(data.map_blend_count / 3);
    std::uint32_t used = 0;
    for (const RetailIsland& island : islands) {
        if (!island.triangle_count || std::size_t{island.first_triangle} + island.triangle_count > data.source_triangle_slot.size()) continue;
        const std::uint32_t first = data.source_triangle_slot[island.first_triangle];
        const std::uint32_t last = data.source_triangle_slot[island.first_triangle + island.triangle_count - 1];
        // One island = one mesh = one material, so its triangles stay consecutive in one list.
        if ((first >> 30) != (last >> 30) || (last & 0x3FFFFFFFu) - (first & 0x3FFFFFFFu) != island.triangle_count - 1)
            throw std::runtime_error("S3ISLE: an island is not one run of the visual map's lists");
        const bool blend = (first >> 30) == 2u;
        const std::uint32_t position = first & 0x3FFFFFFFu;
        auto& covered = blend ? blend_covered : opaque_covered;
        if (std::size_t{position} + island.triangle_count > covered.size()) continue;
        const auto& list = blend ? data.blend_indices : data.opaque_indices;
        // The box must hold every vertex of its triangles (a sidecar made for another conversion fails here): retail boxes are
        // tight to float precision (render-cull-islands.md: 0 of 1.65M University triangles outside with 1e-3 relative slack).
        for (std::uint32_t k = 3 * position; k < 3 * (position + island.triangle_count); ++k) {
            const float* p = data.vertices[list[k]].position;
            const auto outside = [](float v, float lo, float hi) {
                const float slack = 1e-3f * (1.f + std::max(std::abs(lo), std::abs(hi)));
                return v < lo - slack || v > hi + slack;
            };
            if (outside(p[0], island.minimum.x, island.maximum.x) || outside(p[1], island.minimum.y, island.maximum.y) ||
                outside(p[2], island.minimum.z, island.maximum.z))
                throw std::runtime_error("S3ISLE: an island's box does not hold its triangles (stale sidecar)");
        }
        for (std::uint32_t k = 0; k < island.triangle_count; ++k) covered[position + k] = true;
        DrawCluster c;
        c.first = position * 3;
        c.count = island.triangle_count * 3;
        c.minimum = island.minimum;
        c.maximum = island.maximum;
        c.area = island.area;
        c.has_area = island.area_tested;
        c.group = island.model;
        const auto m = data.vertices[list[c.first]].material;
        c.cull_back = m < data.materials.size() && (data.materials[m].flags & visual_material_flags::culls_back) != 0;
        (blend ? data.blend_clusters : data.opaque_clusters).push_back(c);
        ++used;
    }
    add_host_clusters(data, data.opaque_indices, data.map_opaque_count, opaque_covered, data.opaque_clusters);
    add_host_clusters(data, data.blend_indices, data.map_blend_count, blend_covered, data.blend_clusters);
    finish_clusters(data, data.opaque_indices, data.opaque_clusters);
    finish_clusters(data, data.blend_indices, data.blend_clusters);
    data.island_clusters = used;
    data.source_triangle_slot = {};
    return used;
}

void attach_actor_instances(VisualMapData& data, const assets::SkaterModel& skater, std::span<const std::uint32_t> vertex_first,
                            std::span<const std::uint32_t> vertex_count) {
    data.actor_instances.assign(vertex_first.size(), {});
    if (data.skater_triangle_position.size() * 3 > skater.indices.size()) throw std::runtime_error("actor instances: triangle table mismatch");
    std::vector<std::vector<std::uint32_t>> positions(vertex_first.size());
    for (std::size_t t = 0; t < data.skater_triangle_position.size(); ++t) {
        const std::uint32_t v = skater.indices[3 * t];
        // The instances' vertex slices are in increasing order (appended one after another).
        const auto it = std::upper_bound(vertex_first.begin(), vertex_first.end(), v);
        if (it == vertex_first.begin()) continue;
        const std::size_t a = static_cast<std::size_t>(it - vertex_first.begin()) - 1;
        if (v >= vertex_first[a] + vertex_count[a]) continue;
        positions[a].push_back(data.skater_triangle_position[t]);
    }
    for (std::size_t a = 0; a < positions.size(); ++a) {
        std::sort(positions[a].begin(), positions[a].end());
        auto& runs = data.actor_instances[a];
        for (const std::uint32_t p : positions[a]) {
            if (!runs.empty() && runs.back().first + runs.back().count == p) runs.back().count += 3;
            else runs.push_back({p, 3});
        }
    }
    data.skater_triangle_position = {};
}

void tag_cluster_residency(const VisualMapData& data, std::span<DrawCluster> opaque, std::span<DrawCluster> blend) {
    if (!data.residency.active()) return;
    const auto& sets = data.residency.material_set;
    const auto tag = [&](std::span<DrawCluster> clusters, const std::vector<std::uint32_t>& list) {
        for (DrawCluster& c : clusters) {
            c.residency = 0;
            if (c.first >= list.size() || list[c.first] >= data.vertices.size()) continue;
            const std::uint32_t material = data.vertices[list[c.first]].material;
            if (material < sets.size()) c.residency = sets[material];
        }
    };
    tag(opaque, data.opaque_indices);
    tag(blend, data.blend_indices);
}

void make_host_clusters(const VisualMapData& data, std::vector<DrawCluster>& opaque, std::vector<DrawCluster>& blend) {
    opaque.clear();
    blend.clear();
    add_host_clusters(data, data.opaque_indices, data.map_opaque_count, std::vector<bool>(data.map_opaque_count / 3), opaque);
    add_host_clusters(data, data.blend_indices, data.map_blend_count, std::vector<bool>(data.map_blend_count / 3), blend);
    finish_clusters(data, data.opaque_indices, opaque);
    finish_clusters(data, data.blend_indices, blend);
}


} // namespace skate3::render
