#include "retail_shadows.hpp"
#include "skate3/viewer/scene_sun.hpp"
#include <cctype>
#include <cmath>
#include <iostream>
#include "skate3/assets/attrib_vlt.hpp"
#include "skate3/assets/big_archive.hpp"
#include "skate3/assets/game_data.hpp"
#include "skate3/assets/rx2_ui_textures.hpp"
#include <bit>
#include <stdexcept>
#include <utility>

namespace skate3::viewer {
namespace {

float be_float(std::span<const std::uint8_t> raw, std::size_t at) {
    if (raw.size() < at + 4) throw std::runtime_error("shadow data: short attribute value");
    return std::bit_cast<float>(std::uint32_t(raw[at]) << 24 | std::uint32_t(raw[at + 1]) << 16 | std::uint32_t(raw[at + 2]) << 8 | raw[at + 3]);
}

const assets::AttribValue& field(const assets::AttribDatabase& db, const assets::AttribCollection& c, std::uint64_t key) {
    const auto resolved = db.resolve_field(c, key);
    if (!resolved || !resolved->value) throw std::runtime_error("shadow data: missing attribute " + assets::attrib_hex_name(key));
    return *resolved->value;
}

} // namespace

namespace {
// One "rendering" collection's cascade settings, its fields resolved through the parents (csm_cas_* -> csm_cas -> cascade_shadowmap).
render::CascadeShadowSettings cascade_settings(const assets::AttribDatabase& db, const assets::AttribCollection& c) {
    const auto* csm = &c;
    const auto number = [&](std::uint64_t key) { return be_float(field(db, *csm, key).raw, 0); };
    render::CascadeShadowSettings s;
    s.half_extent = {number(0x3DA30A653B340F2Eull), number(0x43068E047BC3FEDFull), number(0x519DAFE05B687030ull)};
    s.depth_margin = number(0xAED1DC9295489604ull);          // layout +100 -> S+80
    s.fixed_depth_range = field(db, *csm, 0xFAABDFDD8BC4A547ull).raw.front() != 0;
    s.fixed_near = number(0x6B114AB816CAE7E0ull);            // layout +92 -> S+100
    s.fixed_far = number(0xF4754B764F978624ull);             // layout +96 -> S+104
    s.blur_sigma_5 = number(0x15156791C9303D0Bull);
    s.blur_sigma_3 = number(0xA98B942A445B1E08ull);
    const auto& mask = field(db, *csm, 0x62C03852C5F4D2ABull).raw;
    s.centre_mask = {be_float(mask, 0), be_float(mask, 4), be_float(mask, 8)};
    s.blur_bias = {number(0xDFF18F9762A56E8Dull), 0.f, 0.f, 0.f}; // only .x is written (827FFFB0)
    const auto& self = field(db, *csm, 0x025E617C7D1937D0ull).raw;
    s.self_bias = {be_float(self, 0), be_float(self, 4), be_float(self, 8), number(0x02064C6BA5928870ull)};
    return s;
}
} // namespace

RetailShadowData load_retail_shadow_data(const std::filesystem::path& big_dir, std::string_view location, std::string_view map_stream) {
    RetailShadowData out;
    const auto db_shared = assets::shared_attrib_database(big_dir / "db.big"); const auto& db = *db_shared;
    // 827FFFB0 reads class "rendering"; outside Create-A-Skater (RenderMan+0x20 null) it selects cascade_shadowmap (key
    // 0xB9A92367E7AC68B9) in an open world and csm_park_edit (0x403A4474313B9A01) while the world's IsSkatePark is set (S+0 = 1).
    const auto* csm = db.find_collection("rendering", "cascade_shadowmap");
    if (!csm) throw std::runtime_error("shadow data: rendering/cascade_shadowmap missing");
    out.cascades = out.base = cascade_settings(db, *csm);
    {
        const auto* park = db.find_collection("rendering", "csm_park_edit");
        if (!park) throw std::runtime_error("shadow data: rendering/csm_park_edit missing");
        out.park_cascades = cascade_settings(db, *park); // the near set: every field inherited from cascade_shadowmap (RECOVERED data)
        const auto number = [&](std::uint64_t key) { return be_float(field(db, *park, key).raw, 0); };
        // 827FFFB0 828008BC..82800A9C: S+196 / S+200 (far half extents), S+204 / S+208 (far blur sigmas), S+224 = g_CSMExpBias x / y / z
        // (w 0). Field keys: the 64-bit attribute hashes whose low words 827FFFB0 passes to Collection::GetData.
        out.park.half_extent = {number(0xFF7F52CA13CD5102ull), number(0xE9B2CEF1205B99B8ull)};
        out.park.blur_sigma_5 = number(0xABB3EEA57D1BF3EBull);
        out.park.blur_sigma_3 = number(0x951EC55AB0D289ECull);
        out.park.exp_bias = {number(0x391A7E928342838Eull), number(0x355F099BB1E17D37ull), number(0x9F411DAF1C905D9Aull), 0.f};
    }
    if (!map_stream.empty()) {
        // 827FFFB0 82800AE8..82800D5C (S+0 == 1 and sGameInfo.worldFile set): sub_82453620 = FindCollection(world class
        // 0xBC69C54E6E102D88, the current world's key); S+240 = 249F91DD6BAA9EEA, S+244 = 737993802836B365, S+256 / S+272 / S+288 =
        // 281597C51E312AFC / C26D37D18EF0D13E / 0BE437DB23DB8B29 (vectors). HOST: the port knows the converted map's stream, not the
        // world variant, so it takes the first world collection whose (inherited) stream field 2A655E8A29C1F642 is "DIST_<map>": in
        // db.big the fields are authored only on default_skateparks (299283C42DCF99EA) and the four stream parents (MegaPark,
        // StartPark, DownTownSkatePark, IndustrialSkatePark), so every variant of one stream resolves the same values (RECOVERED data).
        const auto lower = [](std::string s) { for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c))); return s; };
        const auto want = "dist_" + lower(std::string(map_stream));
        constexpr std::uint64_t world_class = 0xBC69C54E6E102D88ull, stream_field = 0x2A655E8A29C1F642ull;
        for (const auto& c : db.collections()) {
            if (c.class_key != world_class) continue;
            const auto stream = db.resolve_field(c, stream_field);
            if (!stream || !stream->value || !stream->value->is_text() || lower(stream->value->text()) != want) continue;
            const auto f = [&](std::uint64_t key) -> const assets::AttribValue* {
                const auto r = db.resolve_field(c, key);
                return r && r->value ? r->value : nullptr;
            };
            const auto* near_h = f(0x249F91DD6BAA9EEAull);
            const auto* far_h = f(0x737993802836B365ull);
            const auto* dyn = f(0x281597C51E312AFCull);
            const auto* expc = f(0xC26D37D18EF0D13Eull);
            const auto* self = f(0x0BE437DB23DB8B29ull);
            if (!near_h || !far_h || !dyn || !expc || !self) continue;
            // Missing fields read Attrib's null 0.0 in TU3; every park world here authors all five (checked above).
            out.park.near_height = be_float(near_h->raw, 0);
            out.park.min_far_height = be_float(far_h->raw, 0);
            const auto vec = [&](const assets::AttribValue& v) {
                return std::array<float, 4>{be_float(v.raw, 0), be_float(v.raw, 4), be_float(v.raw, 8), be_float(v.raw, 12)};
            };
            out.park.dynamic_colour = vec(*dyn);
            out.park.exponential_colour = vec(*expc);
            out.park.self_colour = vec(*self);
            out.park_world = stream->value->text();
            break;
        }
    }
    {
        // 827FFFB0 82800740..82800854: S+176 = 0x0FB8D6F785615EBE (vector3), S+192 = 0x7CF59B3581056A13, read by WorldShadowView's
        // fit 827FCC60. In an open world the collection is cascade_shadowmap (a park world selects csm_park_edit, but its S+0 = 1
        // skips the world-shadow pass, so its 50 m extent is never drawn).
        const auto& mask = field(db, *csm, 0x0FB8D6F785615EBEull).raw;
        out.world.centre_mask = {be_float(mask, 0), be_float(mask, 4), be_float(mask, 8)};
        out.world.half_extent = be_float(field(db, *csm, 0x7CF59B3581056A13ull).raw, 0);
    }
    if (location == "cas") {
        // Create-A-Skater: each cac_camera names its own collection (Hash_241CC15BA939C1BA, CasCamera::SetTargetState 0x82531868 ->
        // the render manager's override, used by 827FFFB0). csm_cas sets a fixed depth range (199.9 .. 202, the retail set stands at
        // y = 200; this set was packed at y = 0) and each shot its cascade size / centre mask / NIS self bias.
        for (const std::string_view name : {"csm_cas_body", "csm_cas_hat", "csm_cas_head", "csm_cas_face", "csm_cas_rings", "csm_cas_feet",
                                            "csm_cas_board", "csm_cas_legs", "csm_cas_chest", "csm_cas_necklace", "csm_cas_upper",
                                            "csm_cas_lower", "csm_freeskate"}) {
            const auto* c = db.find_collection("rendering", name);
            if (!c) continue;
            auto s = cascade_settings(db, *c);
            if (s.fixed_depth_range) { s.fixed_near -= 200.f; s.fixed_far -= 200.f; }
            // The centre mask scales the camera's forward per world axis (827FC4D0); the set is turned 90 degrees here (a CAS point p
            // shows at (p.z + 7, p.y, -(p.x + 3.5)), main.cpp), so CAS x / z are this set's z / x: unswapped, the body shot's
            // (2.5, -50, -10) put cascade 0 eleven metres behind the camera and nothing near the skater cast or received
            std::swap(s.centre_mask.x, s.centre_mask.z);
            // HOST: retail CAS characters run the *_nisPS programs, which read g_CSMSelfBiasNIS (the reference project's live capture,
            // side-session notes cas-set-rendering.md); the port's *_defaultPS translations read the self bias, so it takes the NIS one
            if (const auto nis = db.resolve_field(*c, 0xBA7033925341206Full); nis && nis->value && nis->value->raw.size() >= 12)
                for (std::size_t k = 0; k < 3; ++k) s.self_bias[k] = be_float(nis->value->raw, 4 * k);
            out.named.emplace(std::string(name), s);
        }
    }

    const auto* where = db.find_collection("render_locations", location);
    if (!where) throw std::runtime_error("shadow data: render_locations/" + std::string(location) + " missing");
    const auto sun = db.resolve_field(*where, std::string_view("sun_position"));
    if (!sun || !sun->value) throw std::runtime_error("shadow data: sun_position missing");
    out.sun = {be_float(sun->value->raw, 0), be_float(sun->value->raw, 4), be_float(sun->value->raw, 8)};
    // render_locations use_world_onto_object_shadow (attrib_hash64 of the name; every gameplay location and park sets it,
    // cas / cas_photo / trick_guide clear it). INFERRED: 827F82F8's RenderMan+0xA0 render_locations layout byte +1 is this bool
    // (TU3's layout holds two bools, use_world_sh_probes then this one; the partial-symbol type lists two more from another build).
    if (const auto f = db.resolve_field(*where, 0xAA2F34032ACF5BFFull); f && f->value && !f->value->raw.empty())
        out.world_onto_object_shadow = f->value->raw.front() != 0;
    if (viewer::scene_sun_yaw_degrees != 0.f) { // character-creator set is turned (see scene_sun.hpp)
        const float yaw = viewer::scene_sun_yaw_degrees * 3.14159265358979f / 180.f, c = std::cos(yaw), si = std::sin(yaw);
        const float px = out.sun.x, pz = out.sun.z;
        out.sun.x = px * c + pz * si;
        out.sun.z = -px * si + pz * c;
    }

    // 827F1710 fills f_DeckAO_Params x/y/z from these deck_ao fields (INFERRED:
    // the post-FX collection at +2368 is rendering/deck_ao; it alone holds them).
    const auto* deck = db.find_collection("rendering", "deck_ao");
    if (!deck) throw std::runtime_error("shadow data: rendering/deck_ao missing");
    const auto deck_number = [&](std::uint64_t key) { return be_float(field(db, *deck, key).raw, 0); };
    out.deck_params = {deck_number(0x196AED84AB3EF932ull), deck_number(0xC80DF1088E67A19Bull), deck_number(0xC5415DD3823B6B29ull), 0.f};
    out.deck_colour = {0.f, 0.f, 0.f, 0.f};

    const assets::BigArchive boot(big_dir / "miscboot.big");
    const auto* entry = boot.find("data/content/textures/globaltextures.rx2");
    if (!entry) throw std::runtime_error("shadow data: globaltextures.rx2 missing from miscboot.big");
    const auto rx2 = boot.read(*entry);
    out.board_occlusion = assets::decode_rx2_rgb565_texture(rx2, "board_occlusion.Texture");
    if (!out.board_occlusion) throw std::runtime_error("shadow data: board_occlusion.Texture missing");
    out.vignette_gradient = assets::decode_rx2_texture(rx2, "vignette_gradient.Texture");
    if (!out.vignette_gradient) out.vignette_gradient = assets::decode_rx2_rgb565_texture(rx2, "vignette_gradient.Texture");
    return out;
}

} // namespace skate3::viewer
