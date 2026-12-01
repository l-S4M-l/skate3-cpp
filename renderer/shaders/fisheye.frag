#version 450
// TU3's postfx_basictex_fisheyePS (shaders_final.big; translated ucode, research/PARTY_PLAY.md section 13): the final post pass
// PostFX sub_827EE180 draws while PostFX+3420 has 0x20 / 0x1000 (an NIS or ICE camera): the barrel warp and the round lens
// vignette. Literals c254 (-1, 0.5, 0, 0), c255 (-0.5, -0.8888889, 1, 1.7777778):
//   p = ((u - 0.5) * 16/9, v - 0.5, u - 0.5); rr = (u - 0.5)^2 + (v - 0.5)^2; r = length(p.xy)
//   scene = tex(f_video_screen_texture, (u - 0.5, v - 0.5) * (f_Fisheye_Warp.x * rr^2 + f_Fisheye_Warp.y) + 0.5)
//   vig = tex(f_vignette_texture, (f_VignetteUVOffset.x + 1 - r * f_Fisheye_Warp.z, f_VignetteUVOffset.y))
//   out = scene * ((saturate(vig + f_VignetteUVOffset.w) - 1) * f_bTint.y + 1)
layout(set = 0, binding = 0) uniform sampler2D screen;
layout(set = 0, binding = 1) uniform sampler2D vignette;
layout(push_constant) uniform FisheyePush { vec4 vignette_uv_offset; vec4 warp; vec4 tint; } pc;
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 out_colour;
void main() {
    const vec3 p = vec3(uv.x * 1.7777778 - 0.8888889, uv.y - 0.5, uv.x - 0.5);
    const float rr = p.z * p.z + p.y * p.y;
    const float r = sqrt(p.x * p.x + p.y * p.y);
    const vec4 scene = texture(screen, vec2(p.z, p.y) * (pc.warp.x * rr * rr + pc.warp.y) + 0.5);
    vec4 vig = texture(vignette, vec2(pc.vignette_uv_offset.x + 1.0 - r * pc.warp.z, pc.vignette_uv_offset.y));
    vig = (clamp(vig + pc.vignette_uv_offset.w, 0.0, 1.0) - 1.0) * pc.tint.y + 1.0;
    out_colour = vec4(scene.rgb * vig.rgb, scene.a);
}
