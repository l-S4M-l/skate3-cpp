#version 450
// SPDX-License-Identifier: GPL-3.0-only
// Reference kernel/graph: Skate2 Rust apps/skate2-pc/src/render_postfx_math.rs
// and gpu_renderer/postfx.rs (GPL-3.0, its contributors).
// Extraction/combine from S3 bloom_dof_tap4_minusthresholdPS / combine3PS.
// Blur9 reference: Skate2 render_postfx_math::blur_samples (17 Gaussian taps,
// sigma3, nine bilinear fetches, no truncated-kernel renormalization).
layout(binding=0) uniform sampler2D source;
layout(binding=1) uniform sampler2D low;
layout(binding=2) uniform sampler2D colour_lut;
layout(push_constant) uniform Params {vec4 metrics;vec4 settings;vec4 grade[3];} pc;
layout(location=0) out vec4 result;
float gaussian(float x){return exp(-x*x/18.0)/(sqrt(6.28318530718)*3.0);}
vec3 blur(vec2 uv,vec2 direction){
    vec3 c=texture(source,uv).rgb*gaussian(0);
    for(int i=1;i<=4;++i){float a=gaussian(float(2*i-1)),b=gaussian(float(2*i));float w=a+b;vec2 o=direction*(float(2*i)-a/w);
        c+=(texture(source,uv+o).rgb+texture(source,uv-o).rgb)*w;}
    return c;
}
void main(){
    vec2 uv=gl_FragCoord.xy/pc.metrics.xy;int stage=int(pc.metrics.z);
    vec2 texel=1.0/vec2(textureSize(source,0));vec3 c;float alpha=1.0;
    if(stage==0||stage==1){
        vec4 a=texture(source,uv-texel),b=texture(source,uv+vec2(texel.x,-texel.y));
        vec4 d=texture(source,uv+vec2(-texel.x,texel.y)),e=texture(source,uv+texel);
        if(stage==0){
            vec3 average=(e*e+d*d+b*b+a*a).rgb*.25;float range=1.0-pc.settings.x;
            alpha=dot(average,vec3(.3,.4,.3)); // what the live exposure measures (render/live_exposure.hpp)
            range=range>1.0?1.0:range<.1?10.0:range;
            c=clamp((average-pc.settings.x)/range,0.0,1.0)+max(-pc.settings.x,0.0);
            float luma=dot(c,vec3(.3,.6,.1));c=mix(vec3(luma),c,1.0+pc.settings.y);
        }else{vec4 mean=(a+b+d+e)*.25;c=mean.rgb;alpha=mean.a;}
    }else if(stage==2)c=blur(uv,vec2(texel.x,0))*pc.metrics.w;
    else if(stage==3)c=blur(uv,vec2(0,texel.y))*pc.metrics.w;
    else if(stage==4)c=blur(uv,vec2(0,texel.y))*pc.settings.w+texture(low,uv).rgb*pc.metrics.w;
    else {
        uint flags=uint(pc.metrics.w);
        // RECOVERED Xbox postfx_fast_uberPS c254.x bits3FB47AE1.
        c=texture(source,uv).rgb*uintBitsToFloat(0x3fb47ae1u)+((flags&2u)!=0u?texture(low,uv).rgb:vec3(0));
        // Killed It effect (flag 4): the visualfx FxMatrix rows (r, g, b, offset) on (rgb, 1), lerped from identity on the host.
        if((flags&4u)!=0u)c=vec3(dot(pc.grade[0],vec4(c,1)),dot(pc.grade[1],vec4(c,1)),dot(pc.grade[2],vec4(c,1)));
        if((flags&1u)!=0u){
            vec3 p=clamp(vec3(c.g,1.0-c.r,c.b),0.0,1.0)*31.0;
            float z=floor(p.z);vec2 a=vec2((p.x+.5+32.0*z)/1024.0,(p.y+.5)/32.0);
            vec2 b=vec2((p.x+.5+32.0*min(z+1.0,31.0))/1024.0,(p.y+.5)/32.0);
            c=mix(texture(colour_lut,a).rgb,texture(colour_lut,b).rgb,fract(p.z));
        }
    }
    result=vec4(clamp(c,0.0,1.0),alpha);
}
