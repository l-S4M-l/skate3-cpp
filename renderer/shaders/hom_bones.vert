#version 450
// ==== Hall of Meat ==== the bones x-ray (FrameParams::bones), skinned on the CPU: TU3's defaulthom vertex shader after its palette.
layout(location = 0) in vec3 in_position;
layout(location = 1) in vec3 in_normal;
layout(location = 2) in vec2 in_uv;
layout(location = 3) in vec3 in_colour;
layout(push_constant) uniform BonePush { mat4 view_projection; vec3 eye; uint texture_id; } pc;
layout(location = 0) out vec3 normal;
layout(location = 1) out vec3 to_eye;
layout(location = 2) out vec2 uv;
layout(location = 3) out vec3 colour;
void main() {
    gl_Position = pc.view_projection * vec4(in_position, 1.0);
    normal = in_normal;
    to_eye = pc.eye - in_position;
    uv = in_uv;
    colour = in_colour;
}
