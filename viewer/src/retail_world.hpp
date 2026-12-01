#pragma once
#include "skate3/assets/skate_map.hpp"
#include "skate3/assets/world_district.hpp"
namespace skate3::viewer {
assets::SkateTexture load_retail_colour_lut(const std::filesystem::path&,std::string_view,bool allow_shipped_candidate=false);
// Authored Attribulator material inputs for supported original world PS programs. g_ViewDotLight (TU3 828012D0 stores it at +0xF0,
// 828018B8..C8) = (response.x + response.y * dot(camera axis, direction), view_y, view_z, 0); view_y is tree_defaultPS's lightmap floor.
struct RetailWorldLighting {std::array<float,4> direction{},response{};float view_y{},view_z{}; bool has_water=false;std::array<std::array<std::array<float,4>,7>,30> water_frames{};
  // A skate.Park world's projected lightmap (TheProjectedLightMapManager 8280FDC0): its map texture id (0 = none) and
  // g_skateparkProjectedTransform[0..1] (828101C0), for the characters' `skatepark` programs (research/SHADOWS.md 10).
  std::uint32_t projected_texture=0;std::array<std::array<float,4>,2> projected_rows{};
  // g_fAnimationTime.y: db.big rendering / tree field 0xA5EBB314832D0BBB (WorldPresentation +0x1D4, 0x82791628; research/TREE_ANIMATION.md).
  float animation_time_y=0.f;};
// `native_sky`: the world sky read from the game data (assets::load_world_sky); else private/retail-sky/<map>.s3skater when present.
RetailWorldLighting load_retail_world_materials(assets::SkateMap&,const std::filesystem::path&,std::string_view,const assets::WorldSky* native_sky=nullptr,
                                                const std::filesystem::path& water_tables={});
}
