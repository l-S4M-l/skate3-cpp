#pragma once
#include "skate3/assets/skate_map.hpp"
#include "skate3/render/shadows.hpp"
#include "skate3/render/vk_renderer.hpp"
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>

// Retail inputs for the dynamic shadows and the deck occlusion, read from the
// user's own disc data (research/SHADOWS.md). Nothing is cached or written.
namespace skate3::viewer {

struct RetailShadowData {
    render::CascadeShadowSettings cascades;  // in use: rendering/cascade_shadowmap, or a CAS camera's collection (named)
    render::CascadeShadowSettings base;      // rendering/cascade_shadowmap
    std::map<std::string, render::CascadeShadowSettings, std::less<>> named; // location "cas": the cac_cameras' csm_* collections
    Vec3 sun{};                              // render_locations/<location>.sun_position
    // Static world-shadow map (research/SHADOWS.md 8): rendering/cascade_shadowmap's S+176 / S+192 fields, and the location's
    // use_world_onto_object_shadow (0xAA2F34032ACF5BFF; 827F82F8 draws the casters only while RenderMan+0xA0's layout byte +1 is set).
    render::WorldShadowSettings world;
    bool world_onto_object_shadow = false;
    // Park worlds (research/SHADOWS.md 9): 827FFFB0 selects rendering/csm_park_edit while the world's IsSkatePark is set (S+0 = 1).
    // `park_cascades` = its near-set fields (inherited from cascade_shadowmap), `park` = its far set + g_CSMExpBias and the world
    // collection's S+240 / S+244 / shadow colours (the collection of the map's stream; `park_world` names the one found).
    render::CascadeShadowSettings park_cascades;
    render::ParkShadowSettings park;
    std::string park_world;
    std::array<float, 4> deck_params{};      // rendering/deck_ao (f_DeckAO_Params)
    std::array<float, 4> deck_colour{};      // f_DeckAO_Colour (827F1710 b <= 0 branch: zero)
    std::optional<assets::SkateTexture> board_occlusion; // globaltextures.rx2 board_occlusion.Texture
    // ==== Party Play ==== the fisheye pass's f_vignette_texture: globaltextures.rx2 vignette_gradient.Texture (PostFX::SetTexturePointers
    // 827ED6A0 binds it at PostFX+3048, research/PARTY_PLAY.md section 13); none when the archive lacks it.
    std::optional<assets::SkateTexture> vignette_gradient;
};

// `big_dir` holds db.big and miscboot.big. Throws std::runtime_error on missing data. `map_stream` (the converted map's name, e.g.
// "StartPark") picks the world collection of a park world for the park set's world fields.
RetailShadowData load_retail_shadow_data(const std::filesystem::path& big_dir, std::string_view location, std::string_view map_stream = {});

} // namespace skate3::viewer
