#version 450
#extension GL_EXT_nonuniform_qualifier : require
// TU3's defaulthom pixel shader (RECOVERED, research/HOM_BAIL_VISUALS.md): i_boneClr = the vertex colour, i_colorParams = (0.5, 0.3)
// (rendering/hall_of_meat_skeleton), m_params = material_character/default_hom's ([0].y = 1, [1].w = 2). Left out: its fog, which adds
// nothing at a bail's distance.
layout(set = 0, binding = 0) uniform texture2D images[];
layout(set = 0, binding = 1) uniform sampler image_samplers[2];
layout(push_constant) uniform BonePush { mat4 view_projection; vec3 eye; uint texture_id; } pc;
layout(location = 0) in vec3 normal;
layout(location = 1) in vec3 to_eye;
layout(location = 2) in vec2 uv;
layout(location = 3) in vec3 colour;
layout(location = 0) out vec4 out_colour;
void main() {
    vec3 t = texture(sampler2D(images[nonuniformEXT(pc.texture_id + 1u)], image_samplers[1]), uv).rgb;
    t *= t;
    const vec3 bone = max(t, vec3(0.3)) * colour;
    const float edge = 1.0 - clamp(dot(normalize(normal), normalize(to_eye)), 0.0, 1.0);
    const vec3 c = t * (1.0 - edge * edge) * 0.5 * (t - bone) + bone;
    const vec3 low = clamp(1.0 - c, 0.0, 1.0);
    out_colour = vec4(sqrt(abs(0.5 * (max(c * 0.25 + 0.75, vec3(1.0)) - low * low))), 1.0);
}
