#version 450
layout(set=0,binding=1,std430) readonly buffer Materials {uvec4 materials[];};
#if defined(SKATE3_NATIVE_CHARACTER) || defined(SKATE3_NATIVE_WORLD)
#extension GL_EXT_nonuniform_qualifier : require
layout(set=0,binding=0) uniform texture2D textures[];
layout(set=0,binding=2) uniform sampler samplers[4];
float native_strip(uint id,int index){return uintBitsToFloat(packUnorm4x8(texelFetch(sampler2D(textures[nonuniformEXT(id)],samplers[0]),ivec2(index,0),0)));}
vec4 native_strip4(uint id,int index){return vec4(native_strip(id,index),native_strip(id,index+1),native_strip(id,index+2),native_strip(id,index+3));}
// A world material's bank float (viewer/src/retail_world.cpp: 96 words per material, 256 words per row).
float s3_bank_float(uint profile,uint material,uint word){uint index=(material-1u)*96u+word;return uintBitsToFloat(packUnorm4x8(texelFetch(sampler2D(textures[nonuniformEXT(profile)],samplers[0]),ivec2(index%256u,index/256u),0)));}
vec4 s3_bank_four(uint profile,uint material,uint word){return vec4(s3_bank_float(profile,material,word),s3_bank_float(profile,material,word+1u),s3_bank_float(profile,material,word+2u),s3_bank_float(profile,material,word+3u));}
#endif
// Visual map geometry from the converted .skate intermediate. Authored space, unchanged.
layout(location = 0) in vec3 in_position;
layout(location = 1) in vec2 in_uv;
layout(location = 2) in vec2 in_lightmap_uv;
layout(location = 3) in uint in_material;
layout(location = 4) in vec2 in_decal_uv;
layout(location = 5) in vec3 in_normal;
layout(location = 6) in vec4 in_tangent; // int8 frame: xyz tangent, w handedness (0 when absent)
layout(location = 12) in float in_binormal_z; // S3SKTR05 aliases the final four vertex bytes as float
layout(location = 13) in uvec2 in_decal_bits; // decal_uv's raw bits (vk_renderer.cpp): an environment.decal2 vertex's packed halves

// The frame block (map.frag ShadowFrame, set 1 binding 0): only g_fAnimationTime, its `water_time` member (GraphicsMan+0x443D0, device
// parameter 0xE5A76988, written by Sk8::WorldPresentation::Update 0x82791628; vk_renderer.cpp ShadowUniform asserts the offset).
layout(set = 1, binding = 0, std140) uniform ShadowFrame { layout(offset = 336) vec4 water_time; } s3_frame;

layout(push_constant) uniform Push {
    mat4 view_projection;
    vec4 camera_position;
    uvec4 mode;   // x map view
    uvec4 extra;  // x render width, y exposure (float bits), w glass response
} pc;

layout(location = 0) out vec2 uv;
layout(location = 1) out vec2 lightmap_uv;
layout(location = 2) flat out uint material;
layout(location = 3) out vec2 decal_uv;
layout(location = 4) out vec3 world_position;
layout(location = 5) out vec3 world_normal;
layout(location = 6) out vec4 world_tangent;
// HOST: the split world variant (SKATE3_MAP_SPLIT without SKATE3_NATIVE_CHARACTER, the world map pipelines) has no character fog: only
// the character programs read it, and the world variant of map.frag has no input for it (docs/rendering/WORLD_MATERIALS.md).
#if !defined(SKATE3_MAP_SPLIT) || defined(SKATE3_NATIVE_CHARACTER)
#define SKATE3_MAP_FOG 1
layout(location = 7) out vec4 native_fog;
#endif
layout(location = 8) out vec3 native_n;
layout(location = 9) out vec3 native_t;
layout(location = 10) out vec3 native_b;
layout(location = 11) out vec2 native_uv2;
// treeanimate_defaultVS o2.xy (the i_noise uv, in TU3's uv space); only for visual_material_flags::tree_animate (research/TREE_ANIMATION.md).
layout(location = 12) out vec2 tree_noise_uv;
// decal2environment_defaultVS o5.zw (the i_decal2 coordinate, flipped like decal_uv); only for visual_material_flags::decal2_uv
// (research/WORLD_MATERIALS_DECAL2.md), else 0.
layout(location = 13) out vec2 decal2_uv;

void main() {
    gl_Position = pc.view_projection * vec4(in_position, 1.0);
    uv = in_uv;                        // writer's V flip and row flip cancel: sample as stored
    lightmap_uv = abs(in_lightmap_uv); // sign bits carry frame data (pipeline convention)
    native_uv2 = in_lightmap_uv;       // character UV1: preserve signed authored coordinates
    decal_uv = in_decal_uv;            // third UV set (decal role)
    decal2_uv = vec2(0);
    // visual_material_flags::decal2_uv (bit 22 without colorize, bit 9: an actor's look slot shares the byte): the district loader
    // kept both decal coordinates as their stored halves, u low / v high; flipped here as the loader flips every other v
    if((materials[3u*in_material+1u].w&(4194304u|512u))==4194304u){
        const vec2 d=unpackHalf2x16(in_decal_bits.x),d2=unpackHalf2x16(in_decal_bits.y);
        decal_uv=vec2(d.x,1.0-d.y);decal2_uv=vec2(d2.x,1.0-d2.y);
    }
    material = in_material;
    world_position = in_position;      // map geometry is authored in world space
    world_normal = in_normal;
    world_tangent = in_tangent;
    // Input bridge until original native vertex fetches are patched. The native
    // character VS (e.g. cacstamp_shift_defaultVS o1..o3) publishes authored T, B
    // and cross(T,B), which is the authored outward normal. Bundles without
    // authored T/B (board V2/V3, character V1/V4) only carry a UV-derived int8 T
    // whose w is the UV handedness, so cross(T, cross(N,T)*w) = w*N: every
    // mirrored-UV face would be lit inside out (the deck's whole top and bottom
    // are w = -1). Publish the bundle's authored normal for N instead; T/B stay
    // the explicit HOST reconstruction (normal-map xy orientation unverified).
    native_t=in_tangent.xyz;native_b=cross(in_normal,native_t)*in_tangent.w;native_n=in_normal;
    if((materials[3u*in_material+1u].w&32u)!=0u){
        native_t=in_normal;native_b=vec3(in_decal_uv,in_binormal_z);native_n=cross(native_t,native_b);
        world_normal=native_n;world_tangent=vec4(native_t,1);
    }
    if((materials[3u*in_material+1u].w&64u)!=0u){
        // The converted map stores B in its signed-byte frame, not T.
        native_n=in_normal;native_b=in_tangent.xyz;
        native_t=cross(native_b,native_n)*in_tangent.w;
    }
    if((materials[3u*in_material+1u].w&2048u)!=0u){
        // visual_material_flags::uv_scroll. RECOVERED, TU3 scrollincandescent_defaultVS (shaders_final.big, translated listing):
        //   10  mul r1.x, c9.xxxx, c7.xxxx      g_fAnimationTime.x * i_uAnimationSpeed.x
        //   11  maxs r0._, c9.xx                (g_fAnimationTime.x)
        //   12  muls_prev r1._y__, c8.x         * i_vAnimationSpeed.x
        //   13  add r1.xy__, r1.xyyy, r0.yzzz   + the first uv set
        //   14  max o0, r1, r1                  o0 = (scrolled uv, second uv set)
        // A product then a sum (no fused multiply-add). The bank (viewer/src/retail_world.cpp) holds the material's speeds in words 28
        // / 29. HOST bridge: this uv is TU3's (u, 1 - v) (map.frag native inputs[0]), so the v term is subtracted here.
        uint profile=materials[3u*in_material+2u].w;
        uint index=(in_material-1u)*96u+28u;
        float speed_u=uintBitsToFloat(packUnorm4x8(texelFetch(sampler2D(textures[nonuniformEXT(profile)],samplers[0]),ivec2(index%256u,index/256u),0)));
        index+=1u;
        float speed_v=uintBitsToFloat(packUnorm4x8(texelFetch(sampler2D(textures[nonuniformEXT(profile)],samplers[0]),ivec2(index%256u,index/256u),0)));
        precise float du=s3_frame.water_time.x*speed_u;
        precise float dv=s3_frame.water_time.x*speed_v;
        precise float u=in_uv.x+du;
        precise float v=in_uv.y-dv;
        uv=vec2(u,v);
    }
    tree_noise_uv=vec2(0.0);
    if((materials[3u*in_material+1u].w&4096u)!=0u){
        // visual_material_flags::tree_animate. RECOVERED, TU3 treeanimate_defaultVS (shaders_final.big, translated listing; research/
        // TREE_ANIMATION.md): c7 g_fAnimationTime, c8..c10 m_params[0..2] (bank words 0, 48, 52); r3 = TEXCOORD1 whose z / w (the sway
        // weights) the district loader put in decal_uv; c255 = (-0.5, 0.5, 1, 1/2pi), c254 = (-pi, 2pi). Multiplies and adds stay separate.
        uint profile=materials[3u*in_material+2u].w;
        vec4 m0=s3_bank_four(profile,in_material,0u),m1=s3_bank_four(profile,in_material,48u),m2=s3_bank_four(profile,in_material,52u);
        precise float t=s3_frame.water_time.x;
        precise float r1x=in_decal_uv.x+(-0.5);               //  7 add r1.xy, r3.zwww, c255.xxxx
        precise float r1y=in_decal_uv.y+(-0.5);
        precise float sum=in_decal_uv.x+in_decal_uv.y;          //  7 adds r0.x, r3.zw
        precise float r1z=(-1.0)-(-sum);                        //  8 subsc r1.z, -c255.z, -r0.x
        precise vec3 r1=vec3(r1x,r1y,r1z);
        precise vec3 a=-r1+vec3(t);                             //  9 add r3.xyz, -r1.xyzz, c7.xxxx
        precise vec3 r4=r1*m2.xyz;                              // 10 mul r4, r1.xyzz, c10
        precise float r4w=r1z*m2.w;
        precise vec3 b=a*m1.xyz+r4;                             // 11 mad r3.xyz, r3, c9.xyz, r4
        precise vec3 c=b*uintBitsToFloat(0x3E22F983u)+0.5;      // 12 mad r3.xyz, r3, c255.wwww, c255.yyyy
        precise vec3 f=fract(c);                                // 13 frc
        precise vec3 ang=f.xzy*uintBitsToFloat(0x40C90FDBu)+uintBitsToFloat(0xC0490FDBu); // 14 mad r3.xyz, r3.xzyy, c254.yyyy, c254.xxxx
        precise float amp_y=r1y*m1.w;                           // 15 mul r3.w, r1.yyyy, c9.wwww
        precise float dz=r4w*sin(ang.y);                        // 15 / 16 sin; mul r3.y, r4.wwww, r1.wwww
        precise float dy=amp_y*sin(ang.z);                      // 16 / 17 sin; mul r3.z, r3.wwww, r1.wwww
        precise float amp_x=m0.w*r1x;                           // 17 mulsc r1.x, c8.w, r1.x
        precise float dx=amp_x*sin(ang.x);                      // 18 / 19 sin; mul r3.x, r1.x, r1.z
        precise vec3 p=in_position+vec3(dx,dy,dz);              // 20 add r0.xyz, r3.xyzz, r0.ywzz (x, z, y order in the registers)
        gl_Position=pc.view_projection*vec4(p,1.0);             // 21..24
        world_position=p;
        // 27 mad o2.xy, -r3.xyyy, c7.yyyy, r2.xyyy: the noise uv in TU3's uv space; HOST bridge: TU3's v = 1 - this uv.y (map.frag inputs[0]).
        precise vec2 tu3_uv=vec2(in_uv.x,1.0-in_uv.y);
        tree_noise_uv=vec2(-dx,-dz)*s3_frame.water_time.y+tu3_uv;
    }
    if((materials[3u*in_material+1u].w&128u)!=0u){
        uint profile=materials[3u*in_material+2u].w;
        uint index=(in_material-1u)*96u+20u; // retail_world.cpp words_per_material
        float anchor=uintBitsToFloat(packUnorm4x8(texelFetch(sampler2D(textures[nonuniformEXT(profile)],samplers[0]),ivec2(index%256u,index/256u),0)));
        gl_Position=pc.view_projection*vec4(in_position+vec3(pc.camera_position.x,anchor,pc.camera_position.z),1);
        gl_Position.z=0.0000001*gl_Position.w; // reference reverse-Z far placement
    }
#ifdef SKATE3_MAP_FOG
    native_fog=vec4(0,0,0,1);
#endif
#ifdef SKATE3_NATIVE_CHARACTER
    uint profile=materials[3u*in_material+2u].w;
    if(profile!=0u&&(materials[3u*in_material+1u].w&8u)!=0u){vec4 ramp=native_strip4(profile,1056),colour=native_strip4(profile,1060);
        precise float distance_to_view=length(in_position-pc.camera_position.xyz);
        precise float scaled=distance_to_view*ramp.x;
        precise float phase=clamp(scaled+ramp.y,0.0,1.0);
        precise float fog_amount=exp2(log2(phase)*ramp.z);
        native_fog=vec4(fog_amount*colour.rgb,1.0+fog_amount*colour.w);
    }
#endif
}
