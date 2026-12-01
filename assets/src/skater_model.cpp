#include "skate3/assets/skater_model.hpp"
#include "skate3/io/long_path.hpp"
#include <fstream>
#include <limits>
#include <stdexcept>
#include <cmath>
#include <cstring>

namespace skate3::assets {
namespace {
class Reader {
public:
    explicit Reader(const std::filesystem::path& path) : in_(path, std::ios::binary) {
        if (!in_) throw std::runtime_error("skater bundle: cannot open " + path.string());
        in_.seekg(0, std::ios::end);
        const auto end = in_.tellg();
        if (end < 0) throw std::runtime_error("skater bundle: cannot determine file size");
        remaining_ = static_cast<std::uint64_t>(end);
        in_.seekg(0, std::ios::beg);
    }
    void bytes(void* dst, std::size_t n) {
        if (n > remaining_) throw std::runtime_error("skater bundle: truncated input");
        in_.read(static_cast<char*>(dst), static_cast<std::streamsize>(n));
        if (!in_) throw std::runtime_error("skater bundle: read failed");
        remaining_ -= n;
    }
    template <class T> T scalar() {
        T v{};
        bytes(&v, sizeof v);
        return v;
    }
    std::string string() {
        const auto n = scalar<std::uint16_t>();
        std::string s(n, '\0');
        bytes(s.data(), s.size());
        return s;
    }
    std::uint64_t remaining() const { return remaining_; }
private:
    skate3::io::ifstream in_;
    std::uint64_t remaining_{};
};

template <class T> void limit_count(std::uint32_t count, std::uint64_t max_bytes, const char* label) {
    if (count > max_bytes / sizeof(T)) throw std::runtime_error(std::string("skater bundle: invalid ") + label + " count");
}
} // namespace

SkaterModel load_skater_model(const std::filesystem::path& path) {
    Reader r(path);
    char magic[8]{};
    r.bytes(magic, sizeof magic);
    const std::string_view version(magic, sizeof magic);
    // V6 is the retail RX2 skin (joint palette, inverse binds, finger bones); V7 is
    // the V3 rigid board with V5's authored full-float T/B vertex layout.
    const bool weighted_board = version == "S3SKTR09";
    const bool native_rigid = weighted_board || version == "S3SKTR10";
    const bool retail_skin = version == "S3SKTR06";
    const bool rig = native_rigid || version == "S3SKTR03" || version == "S3SKTR07";
    const bool native_frames = native_rigid || version == "S3SKTR05" || retail_skin || version == "S3SKTR07";
    const bool skinned = weighted_board || version == "S3SKTR04" || version == "S3SKTR05" || retail_skin;
    const bool rigid = rig || version == "S3SKTR02";
    if (!rigid && !skinned && version != "S3SKTR01") throw std::runtime_error("skater bundle: bad magic/version");
    const auto vertex_count = r.scalar<std::uint32_t>();
    const auto index_count = r.scalar<std::uint32_t>();
    const auto material_count = r.scalar<std::uint32_t>();
    const auto texture_count = r.scalar<std::uint32_t>();
    limit_count<SkateVertex>(vertex_count, r.remaining(), "vertex");
    SkaterModel out;
    out.native_frames=native_frames;
    out.vertices.resize(vertex_count);
    for (auto& v : out.vertices) r.bytes(&v, sizeof v);
    limit_count<std::uint32_t>(index_count, r.remaining(), "index");
    out.indices.resize(index_count);
    for (auto& i : out.indices) i = r.scalar<std::uint32_t>();
    if (material_count > 65535u) throw std::runtime_error("skater bundle: too many materials");
    out.materials.reserve(material_count);
    for (std::uint32_t i = 0; i < material_count; ++i) {
        SkaterMaterial m;
        m.name = r.string();
        m.albedo = r.scalar<std::uint32_t>();
        m.alpha_mode = r.scalar<std::uint32_t>();
        m.alpha_cutoff = r.scalar<float>();
        m.native_frame=native_frames;
        out.materials.push_back(std::move(m));
    }
    if (texture_count > 65535u) throw std::runtime_error("skater bundle: too many textures");
    out.textures.reserve(texture_count);
    for (std::uint32_t i = 0; i < texture_count; ++i) {
        SkateTexture t;
        t.name = r.string();
        t.width = r.scalar<std::uint32_t>();
        t.height = r.scalar<std::uint32_t>();
        const auto byte_count = r.scalar<std::uint32_t>();
        const auto pixels = static_cast<std::uint64_t>(t.width) * t.height;
        if (!t.width || !t.height || pixels > std::numeric_limits<std::uint32_t>::max() / 4u ||
            pixels * 4u != byte_count || byte_count > r.remaining())
            throw std::runtime_error("skater bundle: invalid texture dimensions");
        t.rgba.resize(byte_count);
        r.bytes(t.rgba.data(), t.rgba.size());
        out.textures.push_back(std::move(t));
    }
    if (rigid) {
        out.rigid_bodies.resize(vertex_count);
        r.bytes(out.rigid_bodies.data(), out.rigid_bodies.size());
        for (auto body : out.rigid_bodies)
            if (body >= 7) throw std::runtime_error("skater bundle: rigid body outside board");
    }
    if (rig) {
        auto& data = out.board_rig.emplace();
        for (auto& matrix : data.bind) for (auto& v : matrix) {
            v = r.scalar<float>();
            if (!std::isfinite(v)) throw std::runtime_error("skater bundle: non-finite bind matrix");
        }
        for (auto& v : data.settings) {
            v = r.scalar<float>();
            if (!std::isfinite(v) || v < 0.f) throw std::runtime_error("skater bundle: invalid pose setting");
        }
    }
    if (skinned) {
        auto& skin = out.skin.emplace();
        const auto joint_count = r.scalar<std::uint32_t>();
        if(weighted_board && joint_count!=7u)throw std::runtime_error("skater bundle: weighted board needs seven joints");
        if (!joint_count || joint_count > 256u) throw std::runtime_error("skater bundle: invalid joint count");
        for (std::uint32_t j = 0; j < joint_count; ++j) {
            skin.joint_names.push_back(r.string());
            const auto parent = r.scalar<std::int32_t>();
            if (parent < -1 || parent >= static_cast<std::int32_t>(joint_count)) throw std::runtime_error("skater bundle: joint parent out of range");
            skin.joint_parents.push_back(parent);
        }
        if (retail_skin) {
            skin.inverse_bind.resize(joint_count);
            for (auto& matrix : skin.inverse_bind)
                for (float& lane : matrix) {
                    lane = r.scalar<float>();
                    if (!std::isfinite(lane)) throw std::runtime_error("skater bundle: non-finite inverse bind matrix");
                }
        }
        skin.joints.resize(vertex_count);
        skin.weights.resize(vertex_count);
        for (std::uint32_t i = 0; i < vertex_count; ++i) {
            r.bytes(skin.joints[i].data(), 4);
            float sum = 0.f;
            for (auto& w : skin.weights[i]) { w = r.scalar<float>(); if (!std::isfinite(w) || w < 0.f) throw std::runtime_error("skater bundle: invalid skin weight"); sum += w; }
            if (std::abs(sum - 1.f) > 1e-3f) throw std::runtime_error("skater bundle: skin weights are not normalized");
            for (const auto j : skin.joints[i]) if (j >= joint_count) throw std::runtime_error("skater bundle: skin joint out of range");
        }
    }
    if (r.remaining()) throw std::runtime_error("skater bundle: trailing data");
    for (const auto i : out.indices)
        if (i >= out.vertices.size()) throw std::runtime_error("skater bundle: index outside vertex array");
    for (const auto& v : out.vertices)
        if (!v.material || v.material > out.materials.size()) throw std::runtime_error("skater bundle: vertex material out of range");
    for (const auto& m : out.materials)
        if (m.albedo > out.textures.size() || m.alpha_mode > 2u) throw std::runtime_error("skater bundle: material reference out of range");
    if(native_frames)for(const auto& v:out.vertices){
        float bz;std::memcpy(&bz,v.tangent_frame,sizeof bz);
        for(float t:v.normal)if(!std::isfinite(t))throw std::runtime_error("skater bundle: nonfinite authored tangent");
        if(!std::isfinite(v.decal_uv[0])||!std::isfinite(v.decal_uv[1])||!std::isfinite(bz))throw std::runtime_error("skater bundle: nonfinite authored binormal");
    }
    return out;
}

std::vector<MaterialMap> load_material_maps(const std::filesystem::path& path) {
    Reader r(path);
    char magic[8]{};
    r.bytes(magic, sizeof magic);
    if (std::string_view(magic, sizeof magic) != "S3MATX01") throw std::runtime_error("material maps: bad magic");
    const auto count = r.scalar<std::uint32_t>();
    if (count > 4096u) throw std::runtime_error("material maps: too many entries");
    std::vector<MaterialMap> out(count);
    for (auto& m : out) {
        m.material = r.string();
        m.kind = r.scalar<std::uint32_t>();
        m.texture.name = m.material + (m.kind == 1 ? "_normal" : m.kind == 2 ? "_specular" : "_params");
        m.texture.width = r.scalar<std::uint32_t>();
        m.texture.height = r.scalar<std::uint32_t>();
        const auto bytes = r.scalar<std::uint32_t>();
        if ((m.kind < 1 || m.kind > 10) || !m.texture.width || !m.texture.height ||
            static_cast<std::uint64_t>(m.texture.width) * m.texture.height * 4u != bytes || bytes > r.remaining())
            throw std::runtime_error("material maps: invalid entry");
        m.texture.rgba.resize(bytes);
        r.bytes(m.texture.rgba.data(), bytes);
    }
    if (r.remaining()) throw std::runtime_error("material maps: trailing data");
    return out;
}

void attach_material_maps(SkaterModel& model, const std::vector<MaterialMap>& maps) {
    for (auto& material : model.materials) {
        material.dynamic_lit = true;
        std::array<std::uint32_t,6> native_textures{material.albedo,0,0,0,0,0};
        for (const auto& m : maps) {
            if (m.material != material.name) continue;
            model.textures.push_back(m.texture);
            const auto id=static_cast<std::uint32_t>(model.textures.size());
            if(m.kind<=3)(m.kind == 1 ? material.normal : m.kind == 2 ? material.specular : material.params)=id;
            else if(m.kind==4)material.native_params=id;
            else native_textures[m.kind-5]=id;
        }
        if(material.native_params){auto& profile=model.textures[material.native_params-1];
            if(profile.height!=1||profile.width!=1064||profile.rgba.size()!=1064u*4u)throw std::runtime_error("Native character input profile truncated");
            const auto get=[&](unsigned word){std::uint32_t value=0;for(unsigned byte=0;byte<4;++byte)value|=std::uint32_t(profile.rgba[word*4+byte])<<(byte*8);return value;};
            if(get(8)!=0x53334e31u||get(7)==0u||get(9)!=15u||(get(10)&~63u)||get(11)>1u)throw std::runtime_error("Invalid native character input profile");
            material.hair_passes=get(11)==1u;
            // TU3 cac_alpha (the Glasses parts' "character.alpha" effect) draws its default pass with its own blend state 8307DE98:
            // SrcAlpha / InvSrcAlpha on colour and alpha (Sk8ProgramStateFactory 82CF5A10, RB_BLENDCONTROL 0x07060706), depth test +
            // write 8307DDAC, cull CW (research/CHARACTER_BLEND.md). Every other character effect is opaque (8307DE80); hair has its
            // own passes. Bank word 7 = generate_character_shader.program_id("cac_alpha_defaultPS") (SHA-256 first word, LE).
            // Not the 0.5 alpha-map cutoff the old pipeline's glb_to_skater gave every part with an alpha map.
            if(get(7)==3829058586u){material.alpha_mode=2;material.blend_depth_write=true;}
            for(unsigned i=0;i<6;++i)if((get(10)&(1u<<i))&&(native_textures[i]==0u||native_textures[i]>model.textures.size()))throw std::runtime_error("Missing native character texture");
            const auto put=[&](unsigned word,std::uint32_t value){for(unsigned byte=0;byte<4;++byte)profile.rgba[word*4+byte]=static_cast<std::uint8_t>(value>>(byte*8));};
            for(unsigned i=0;i<6;++i)put(i,native_textures[i]);
            put(6,material.native_params);
        }
    }
    if(model.native_frames) return; // original T/B streams must not be overwritten by UV reconstruction
    // Per-vertex tangents from triangle UV derivatives, Gram-Schmidt against the
    // normal; w = handedness. Stored as signed bytes (the vertex tangent frame).
    std::vector<std::array<float, 3>> tangent(model.vertices.size()), bitangent(model.vertices.size());
    for (std::size_t t = 0; t + 2 < model.indices.size(); t += 3) {
        const auto& a = model.vertices[model.indices[t]];
        const auto& b = model.vertices[model.indices[t + 1]];
        const auto& c = model.vertices[model.indices[t + 2]];
        float e1[3], e2[3];
        for (unsigned k = 0; k < 3; ++k) { e1[k] = b.position[k] - a.position[k]; e2[k] = c.position[k] - a.position[k]; }
        const float du1 = b.uv[0] - a.uv[0], dv1 = b.uv[1] - a.uv[1], du2 = c.uv[0] - a.uv[0], dv2 = c.uv[1] - a.uv[1];
        const float det = du1 * dv2 - du2 * dv1;
        if (std::abs(det) < 1e-12f) continue;
        const float r = 1.f / det;
        for (unsigned v = 0; v < 3; ++v) {
            const auto index = model.indices[t + v];
            for (unsigned k = 0; k < 3; ++k) {
                tangent[index][k] += (e1[k] * dv2 - e2[k] * dv1) * r;
                bitangent[index][k] += (e2[k] * du1 - e1[k] * du2) * r;
            }
        }
    }
    for (std::size_t i = 0; i < model.vertices.size(); ++i) {
        auto& v = model.vertices[i];
        const float* n = v.normal;
        auto& tg = tangent[i];
        const float d = tg[0] * n[0] + tg[1] * n[1] + tg[2] * n[2];
        for (unsigned k = 0; k < 3; ++k) tg[k] -= n[k] * d;
        const float length = std::sqrt(tg[0] * tg[0] + tg[1] * tg[1] + tg[2] * tg[2]);
        if (!(length > 1e-8f)) { v.tangent_frame[0] = v.tangent_frame[1] = v.tangent_frame[2] = v.tangent_frame[3] = 0; continue; }
        const float cx = n[1] * tg[2] - n[2] * tg[1], cy = n[2] * tg[0] - n[0] * tg[2], cz = n[0] * tg[1] - n[1] * tg[0];
        const auto& bt = bitangent[i];
        const float w = cx * bt[0] + cy * bt[1] + cz * bt[2] < 0.f ? -1.f : 1.f;
        for (unsigned k = 0; k < 3; ++k) v.tangent_frame[k] = static_cast<std::int8_t>(std::lround(tg[k] / length * 127.f));
        v.tangent_frame[3] = static_cast<std::int8_t>(w * 127.f);
    }
}

} // namespace skate3::assets
