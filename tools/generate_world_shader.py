#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Resource-only adapter for owned translated world pixel programs. Output is private."""
import argparse
import hashlib
import json
import re
from pathlib import Path
from generate_character_shader import extract_body

PROGRAMS = ['defaultenvironment_defaultPS', 'baseenvironment_defaultPS',
            'decalenvironment_defaultPS', 'decalenvironment_tileable_defaultPS',
            'decalenvironment_simple_defaultPS', 'decalenvironment_simple_tileable_defaultPS',
            # material environment.decal2 (effect decal2environment: GiVeR Fest's slab, Downtown's road markings): the decal program
            # with a second decal, i_decal2 at the vertex's TEXCOORD3 (VS o5.zw; research/WORLD_MATERIALS_DECAL2.md)
            'decal2environment_defaultPS',
            'alphatestdefaultenvironment_defaultPS','baseenvironmentreflective_defaultPS','baseenvironmentreflective_simple_defaultPS','sky_defaultPS','tree_defaultPS','treeanimate_defaultPS','water_defaultPS','flowingwater_defaultPS','environmentdiffuse_defaultPS',
            # skate.Park pieces (material_environmentpark decal / diffuse / alphatest effects), docs/rendering/WORLD_MATERIALS.md
            'environmentparkdecal_defaultPS','environmentparkdiffuse_defaultPS','environmentparkalphatest_defaultPS',
            # material_water/alpha and flowingalpha (effects wateralpha / flowingwateralpha): the water programs with a blended alpha out
            'wateralpha_defaultPS','flowingwateralpha_defaultPS',
            # skate.Park editor: the `foreground` technique (FNV-1 0xDE8E9032; also technique 0x1202B885) of the three park effects,
            # used for held items in item state 3 / 4 (0x82869008 -> 0x827A5A78, research/park_editor/remaining.md 6.2). Same VS
            # (environmentpark*_defaultVS) as `default`, so the same interpolators; the loader 82CF89C0 binds these .fpo files.
            'environmentparkdecal_foregroundPS','environmentparkdiffuse_foregroundPS','environmentparkalphatest_foregroundPS',
            # skate.Park DMOs (material effects dynamicobject / alphatestdynamicobject). In the editor (RenderMan+0x34786 set)
            # cLivingWorldPresEntity::Update 0x827C1188 picks `skatepark` (FNV-1 0x935F85F9) for an item in state 0 / >= 6, `highlight`
            # (1), 0x14D5E4F4 `selectededges` (2 / 5), `foreground` / 0x1202B885 (3 / 4); the generated SetTechnique tables
            # (82CD1BC0 and the alphatest one, cull/techs.json) bind these programs (loader 82CF89C0). Same VS as the park alphatest
            # effect minus i_tint_colour (dynamicobject_defaultVS), so map.frag's park layout 4.
            'dynamicobject_skateparkPS','dynamicobject_highlightPS','dynamicobject_foregroundPS',
            'alphatestdynamicobject_skateparkPS','alphatestdynamicobject_highlightPS','alphatestdynamicobject_foregroundPS',
            # DMOs outside a skate.Park world (RenderMan+0x34786 = the world's IsSkatePark, written only by 8279EBA0 from the world-load
            # message 0x4B6965CE of 828A2D28; research/park_editor/remaining.md 6.2.3): 0x827C1188 selects `default` (FNV-1 0x2EA8FB98)
            # for state 0 / >= 6, whose SetTechnique binds these (loader 82CF89C0: dynamicobject 83084A24, alphatestdynamicobject
            # 83084730; the alphatest effect's 0x14D5E4F4 binds 83084730 too). Same VS as `skatepark` (83084A1C / 83084728): layout 4.
            'dynamicobject_defaultPS','alphatestdynamicobject_defaultPS',
            # The open-world DMO distance fade (research/park_editor/remaining.md 6.2.2 / 6.2.5): 0x827C1188 selects `ghost` (FNV-1
            # 0xEFCD14BE) while the entity's opacity +0x244 < 1, ahead of the item state; dynamicobject's SetTechnique binds 83084A30
            # for both passes (cull/techs.json): the `default` program recompiled with oC0.w = i_params.x (the opacity). The
            # alphatestdynamicobject effect has no `ghost` (its SetTechnique keeps the previous technique). Same VS: layout 4.
            'dynamicobject_ghostPS',
            # The proxy world (TU3's far LOD, content/proxy<D>_100_Proxy.big; material proxyworld.default, pass `proxy`): drawn for a
            # Pres cell while that cell's full-detail collection is not loaded (cAssetStreamSystem::LoadComplete 8247BB50 /
            # UnloadComplete 8247BD28 hand the cell's proxy to NotifyCollectionPresReg 82C985A8 / PresDReg 82C98850, which deregister /
            # re-register it; research/RENDER_CULL_LOD.md 1.6). proxyworld_defaultVS: o0.xy = uv, o1 = fog (map.frag layout 5).
            'proxyworld_defaultPS',
            # material_incandescent default / backlituvscroll (effects baseincandescent / scrollincandescent): emissive signs and lights.
            # Same PS math (i_diffuse squared x m_params.y, the exposure curve); the scroll VS offsets o0.xy by g_fAnimationTime x
            # (i_uAnimationSpeed, i_vAnimationSpeed). map.frag layout 8.
            # material_incandescent transparent (Downtown's neon signs) is the base program with the texture's alpha put out.
            'baseincandescent_defaultPS','scrollincandescent_defaultPS','transparentincandescent_defaultPS',
            # The world's ocean (the world row's water model, e.g. world/models/DIST_Water: material_ocean default / reflection, effects
            # ocean / oceanreflection; map.frag layouts 6 / 7)
            'ocean_defaultPS','oceanreflection_defaultPS']
# The static world's `skatepark` programs (research/SHADOWS.md 10, round 13). WorldPresEntity / WorldPresEntityOptimesh /
# LooseWorldPresEntity share Update 0x82791CC0 (vtable +0x10, run for every visible entity by SceneRenderView 0x827FA7F0), which
# calls SetTechnique 0x827A5A78 with `skatepark` (FNV-1 0x935F85F9) while RenderMan+0x34786 (the world's IsSkatePark) is set and
# `default` otherwise (RECOVERED). These effects have a `skatepark` technique (cull/techs.json); the sky, trees, water and the
# park pieces' effects do not (their SetPass keeps the `default` pass state: INFERRED). Same VS as `default`; each program is the
# `default` one plus the park far set (shadowAtlasExponential, CSM_Mat_Row*_Exp, g_CSMExpBias, g_ExponentialShadowColour) and
# g_DynamicShadowColour (bundle bindings). viewer/src/retail_world.cpp writes the program id into bank word 27 (word 26 = 2).
SKATEPARK_ENVIRONMENT = ['defaultenvironment', 'baseenvironment', 'decalenvironment', 'decal2environment', 'decalenvironment_tileable',
                         'decalenvironment_simple', 'decalenvironment_simple_tileable', 'alphatestdefaultenvironment',
                         'baseenvironmentreflective', 'baseenvironmentreflective_simple', 'environmentdiffuse']
PROGRAMS += [effect + '_skateparkPS' for effect in SKATEPARK_ENVIRONMENT]
# The `default` program of each park effect -> its `foreground` program (s3_world_foreground_program).
FOREGROUND = {'environmentparkdecal_defaultPS':'environmentparkdecal_foregroundPS',
              'environmentparkdiffuse_defaultPS':'environmentparkdiffuse_foregroundPS',
              'environmentparkalphatest_defaultPS':'environmentparkalphatest_foregroundPS'}
# Item-state techniques (park_session::ItemTechnique: 1 highlight, 2 0x14D5E4F4 selectededges, 3 foreground, 4 0x1202B885) -> the
# program each effect's SetTechnique binds for it, keyed by the material's own program (bank word 24); s3_world_technique_program.
# Absent = the material's program. The park effects' `highlight` program is their default program + i_params[1] (map.frag adds it).
# alphatestdynamicobject's 0x14D5E4F4 binds alphatestdynamicobject_defaultPS (83084730, cull/techs.json), dynamicobject's binds
# dynamicobject_skateparkPS (83084A28) in either world; `highlight` / `foreground` / 0x1202B885 are the same programs whichever of
# `default` / `skatepark` the DMO's state-0 technique is (RECOVERED bindings).
TECHNIQUES = {**{d:{3:f,4:f} for d,f in FOREGROUND.items()},
              'dynamicobject_skateparkPS':{1:'dynamicobject_highlightPS',3:'dynamicobject_foregroundPS',4:'dynamicobject_foregroundPS'},
              'alphatestdynamicobject_skateparkPS':{1:'alphatestdynamicobject_highlightPS',2:'alphatestdynamicobject_defaultPS',
                                                    3:'alphatestdynamicobject_foregroundPS',4:'alphatestdynamicobject_foregroundPS'},
              # 5 = `ghost` (0xEFCD14BE): reached only with the `default` state-0 technique, since the distance fade runs only while
              # Presentation+0x2E658 = !IsSkatePark (8279EBA0), so `ghost_skatepark` (0x2C098A79) never is for a DMO (RECOVERED).
              'dynamicobject_defaultPS':{1:'dynamicobject_highlightPS',2:'dynamicobject_skateparkPS',3:'dynamicobject_foregroundPS',
                                         4:'dynamicobject_foregroundPS',5:'dynamicobject_ghostPS'},
              'alphatestdynamicobject_defaultPS':{1:'alphatestdynamicobject_highlightPS',3:'alphatestdynamicobject_foregroundPS',
                                                  4:'alphatestdynamicobject_foregroundPS'}}
# Bank words 32 + index. skateparkProjectedLightmap / shadowAtlasExponential (41 / 42) are only bound by the park programs: the
# world's projected lightmap (TU3 TheProjectedLightMapManager) and the exponential shadow atlas, which the port does not render (word 0
# = the white slot). i_decal2 (43): decal2environment's second decal (viewer/src/retail_world.cpp; sampled with the default wrap sampler,
# INFERRED: its stains are tiling textures, rsparkstain01tile).
ROLES = ['i_diffuse','i_lightmap','i_normal','i_specular','i_decal','i_detail','i_macrooverlay','i_noise','i_normal2',
         'skateparkProjectedLightmap','shadowAtlasExponential','i_decal2']

def program_id(name):
    value=2166136261
    for b in name.encode(): value=((value^b)*16777619)&0xffffffff
    return value

def adapt(name,meta,source):
    original=extract_body(source);body=original
    bindings={x['fetch']:x['name'] for x in meta['textures']};atlas_rewrites=[]
    substitutions={'xe_uniform_float_constants.float_constants':'c',
      'xe_uniform_fetch_constants.fetch_constants':'fetch',
      'xe_uniform_system_constants.texture_swizzled_signs':'signs',
      'xe_out_fragment_data_0':'native_out','sampler2DArray(':'sampler2D(',
      'textureGrad(samplerCube(':'s3_world_cube_grad(samplerCube(', 'textureLod(samplerCube(':'s3_world_cube_lod(samplerCube(',
      'textureGrad(':'s3_world_grad(','textureLod(':'s3_world_lod('}
    for a,b in substitutions.items(): body=body.replace(a,b)
    body=re.sub(r'xe_in_interpolator_(\d+)\b',r'inputs[\1]',body)
    # Converted world assets flip rows; runtime CSM atlases do not. Keep this
    # resource-coordinate bridge separate from all original ALU expressions.
    for tf,role in bindings.items():
        if role not in ('shadowAtlasBlurred','shadowAtlasDepth','shadowWorld','shadowAtlasExponential'): continue
        for token in dict.fromkeys(re.findall(r'\bxe_texture'+str(tf)+r'_\w+',body)):
            for op in ('grad','lod'):
                old=f's3_world_{op}(sampler2D({token},'
                new=f's3_world_atlas_{op}(sampler2D({token},'
                if old in body: body=body.replace(old,new);atlas_rewrites.append((old,new))
    recovered=re.sub(r'inputs\[(\d+)\]',r'xe_in_interpolator_\1',body)
    for a,b in reversed(atlas_rewrites):recovered=recovered.replace(b,a)
    for a,b in reversed(list(substitutions.items())):
        recovered=re.sub(r'\b'+re.escape(b)+(r'\b' if b[-1].isalnum() else ''),lambda _:a,recovered)
    if recovered!=original: raise ValueError('World equation roundtrip failed '+name)
    bindings={x['fetch']:x['name'] for x in meta['textures']};aliases=[]
    def image(role):
        if role=='shadowAtlasBlurred': return 'shadow_atlas_blurred'
        # The DMO `default` programs (dynamicobject*_defaultPS): shadowAtlasDepth 0x62D9D2F5 = the shadow manager's 1536 x 512 D24S8
        # CSM atlas (+28, research/SHADOWS.md 1-2), the port's per-frame atlas, as for the characters (RECOVERED binding).
        # shadowWorld 0x8AB5C317 = the shadow manager's +36, the 512 x 512 D24S8 static world-shadow map that WorldShadowView
        # (RenderMan+0x19940, 827FCC60 / 827FD0E0) and the pass 827F82F8 render each frame from the world's casters (a render-time
        # product, not retail data): the renderer's world-shadow pass (research/SHADOWS.md 8), read as depth like the atlas.
        if role=='shadowAtlasDepth': return 'shadow_atlas_depth'
        if role=='shadowWorld': return 'shadow_world_depth'
        # shadowAtlasExponential = the shadow manager's +128 (827F7F90, 1024 x 512 G16R16): the park far set's log-space blurred
        # depth, rendered by the renderer while the world is a skate.Park (research/SHADOWS.md 9); a runtime atlas (no row flip).
        if role=='shadowAtlasExponential': return 'shadow_atlas_exp'
        if role=='i_environment': return 'environment_maps[nonuniformEXT(materials[3u*material+2u].y)]'
        return f'textures[nonuniformEXT(s3_world_word(profile,material,{32+ROLES.index(role)}))]'
    def sampler(role):
        # The static world's `skatepark` programs bind the exponential atlas with the same state 8307E028 (defaultenvironment's
        # skatepark sampler function 0x82CCC910, id 2; RECOVERED round 13); their other fetches as the `default` programs'.
        if name.endswith('_skateparkPS') and role=='shadowAtlasExponential': return 'shadow_exp_sampler'
        if name.startswith(('environmentpark','dynamicobject','alphatestdynamicobject')):
            # The projected lightmap (one 512 x 512 texture over the park) takes the lightmap sampler (clamp, bilinear, mip 0;
            # TU3's 8307E034 is D3DTADDRESS_CLAMP, R). The exponential atlas: TU3's sampler state 8307E028 (82CF5A10: linear,
            # D3DTADDRESS_BORDER, white border; environmentparkdiffuse 82CD61C8 id 2, RECOVERED) = map.frag binding 13.
            if role=='shadowAtlasExponential': return 'shadow_exp_sampler'
            if role=='skateparkProjectedLightmap': return 'samplers[1]'
            # the depth atlas and the world-shadow map: TU3's 8307E02C (point, BORDER, white border: an out-of-map lookup is lit;
            # dynamicobject 82CD1098 ids 0 / 1, RECOVERED round 12) = map.frag binding 6
            if role in ('shadowAtlasDepth','shadowWorld'): return 'shadow_point_sampler'
        return 'samplers[3]' if role=='i_decal' and 'tileable' not in name else 'samplers[1]' if name=='sky_defaultPS' and role=='i_specular' else 'samplers[2]' if role=='i_environment' else 'shadow_border_sampler' if role=='shadowAtlasBlurred' else 'samplers[1]' if role=='i_lightmap' else 'samplers[0]'
    for token in dict.fromkeys(re.findall(r'\bxe_texture\d+_\w+',body)):
        tf=int(re.match(r'xe_texture(\d+)_',token)[1]);aliases.append(f'#define {token} {image(bindings[tf])}')
    for token in dict.fromkeys(re.findall(r'\bxe_sampler\d+_\w+',body)):
        tf=int(re.match(r'xe_sampler(\d+)_',token)[1]);aliases.append(f'#define {token} {sampler(bindings[tf])}')
    dynamic={'CSM_Mat_Row0[0]':'s3_frame.csm_row0[0]','CSM_Mat_Row0[1]':'s3_frame.csm_row0[1]',
      'CSM_Mat_Row0[2]':'s3_frame.csm_row0[2]','CSM_Mat_Row1':'s3_frame.csm_row1','CSM_Mat_Row2':'s3_frame.csm_row2',
      'g_ViewDotLight':'s3_frame.view_light','g_CSMBlurBias':'s3_frame.blur_bias','g_vViewPos':'vec4(pc.camera_position.xyz,1)',
      'g_vLightDir':'s3_world_four(profile,material,8)','m_params':'s3_world_four(profile,material,0)',
      'g_envattributes[2]':'s3_world_four(profile,material,4)',
      'g_fAnimationTime':'s3_frame.water_time','g_fPcaMean':'s3_frame.water_pca[0]',
      **{f'm_params[{i}]':f's3_world_four(profile,material,{0 if i==0 else 44+4*i})' for i in range(4)},
      # Park programs (bank words 64..71, viewer/src/retail_world.cpp). The park-world shadow set (research/SHADOWS.md 9) is
      # per-frame S-block data (827FFFB0 with S+0 = 1: rendering/csm_park_edit + the world collection; device parameters registered
      # in 827FDAE8: g_CSMExpBias 0xD44C91A4 = S+224, 0x05C63F06 / 0x1D0598D0 / 0x460C7085 = S+256 / S+272 / S+288), so these read
      # the frame block: the far set's rows CSM_Mat_Row*_Exp (shadow manager +12 / +16 / +20), zero while it is off. In an open
      # world g_CSMExpBias is 0 (cascade_shadowmap authors none) and the colours (0.2, 0.2, 0.2, 1): the exponential term is 1.
      'g_skateparkProjectedTransform[0]':'s3_world_four(profile,material,64)','g_skateparkProjectedTransform[1]':'s3_world_four(profile,material,68)',
      'g_CSMExpBias':'s3_frame.exp_bias','g_DynamicShadowColour':'s3_frame.dynamic_shadow_colour',
      'g_ExponentialShadowColour':'s3_frame.exp_shadow_colour',
      # i_params[1] of the DMO `highlight` programs: selection[1] (0x827C1188 state 1 writes i_vtx_params xyz; INFERRED the same
      # register as the presentation entity's +528 of 0x82869008), the frame's park_highlight.
      'i_params[1]':'s3_frame.park_highlight',
      # i_params of dynamicobject_ghostPS (oC0.w = i_params.x): the entity's +0x210 vector, (1, 0, 0, 0) from the ctor 827C0FD0
      # (8232F660) with x = the opacity written by 0x827C1188 every update. map.frag sets s3_dmo_params from the vertex per prop.
      'i_params':'s3_dmo_params',
      # dynamicobject*_defaultPS: g_CSMSelfBias 0x543BAEDB (S+144, the characters' per-frame value); WorldShadow_MatRow[0..2]
      # (the static world-shadow rows, 827F82F8: the WorldShadowView matrix's columns 0..2; zero while its pass is off).
      'g_CSMSelfBias':'s3_frame.self_bias',
      **{f'WorldShadow_MatRow[{k}]':f's3_frame.world_row[{k}]' for k in range(3)},
      'CSM_Mat_Row0_Exp[0]':'s3_frame.exp_row0[0]','CSM_Mat_Row0_Exp[1]':'s3_frame.exp_row0[1]',
      'CSM_Mat_Row1_Exp':'s3_frame.exp_row1','CSM_Mat_Row2_Exp':'s3_frame.exp_row2',
      **{f'g_fPcaWeights{ch}_{i}':f's3_frame.water_pca[{1+2*j+i}]' for j,ch in enumerate('RGB') for i in range(2)}}
    count=max(x['packed'] for x in meta['float_constants'])+1
    setup=[f'vec4 s3_world_{name}(uint profile,uint material,vec4 inputs[16]) {{',f'vec4 c[{count}];vec4 native_out;',
      'uvec4 fetch[48];uvec4 signs[2];for(int i=0;i<48;++i)fetch[i]=uvec4(0);signs[0]=signs[1]=uvec4(0);']
    for c in meta['float_constants']:
        expr='uintBitsToFloat(uvec4('+','.join('0x'+w+'u' for w in c['literal_words'])+'))' if 'literal_words' in c else dynamic[c['name']]
        setup.append(f'c[{c["packed"]}]={expr};')
        if c['name']=='g_envattributes[2]':setup.append(f'c[{c["packed"]}].x=uintBitsToFloat(pc.extra.z)*uintBitsToFloat(pc.extra.y);')
    for tf,role in bindings.items():
        index,component=divmod(tf*6+2,4)
        extent='uint(size.x-1)' if name=='sky_defaultPS' and role=='i_specular' else 'uint(size.x-1)|(uint(size.y-1)<<13)'
        kind='samplerCube' if role=='i_environment' else 'sampler2D'
        setup.append(f'{{ivec2 size=textureSize({kind}({image(role)},{sampler(role)}),0);fetch[{index}][{component}]=({extent});}}')
    return '\n'.join(x for x in source.splitlines() if x.startswith('spirv_instruction(')), '\n'.join(aliases+setup)+body+'\nreturn native_out;\n}\n'+'\n'.join('#undef '+a.split()[1] for a in aliases), {'program':name,'id':program_id(name),'equation_roundtrip_exact':True,'body_sha256':hashlib.sha256(original.encode()).hexdigest()}

def main():
    p=argparse.ArgumentParser();p.add_argument('bundle',type=Path);p.add_argument('output',type=Path);a=p.parse_args()
    if a.output.parent.name!='generated':raise ValueError('Output must be an ignored generated folder (generated/ in a build folder, or src/generated)')
    declarations=set();code=[];proof=[]
    for name in PROGRAMS:
        d,c,r=adapt(name,json.loads((a.bundle/(name+'.bindings.json')).read_text()),(a.bundle/(name+'.glsl')).read_text())
        declarations.update(d.splitlines());code.append(c);proof.append(r)
    # Dispatch by program id (bank word 24 = program_id of the material's program); s3_native_world_program takes an explicit id
    # so map.frag can run another technique's program of the same effect (the park `foreground` programs).
    switch='vec4 s3_native_world_program(uint program,uint profile,uint material,vec4 inputs[16]){switch(program){\n'
    switch+='\n'.join(f'case {program_id(n)}u:return s3_world_{n}(profile,material,inputs);' for n in PROGRAMS)+'\n}return vec4(1,0,1,1);}\n'
    switch+='vec4 s3_native_world(uint profile,uint material,vec4 inputs[16]){return s3_native_world_program(s3_world_word(profile,material,24),profile,material,inputs);}\n'
    switch+='uint s3_world_foreground_program(uint program){switch(program){\n'
    switch+='\n'.join(f'case {program_id(d)}u:return {program_id(f)}u;' for d,f in FOREGROUND.items())+'\n}return program;}\n'
    switch+='uint s3_world_technique_program(uint program,uint technique){switch(program){\n'
    for d,table in TECHNIQUES.items():
        switch+=f'case {program_id(d)}u:switch(technique){{'+''.join(f'case {t}u:return {program_id(p)}u;' for t,p in sorted(table.items()))+'}break;\n'
    switch+='}return program;}\n'
    a.output.parent.mkdir(parents=True,exist_ok=True);a.output.write_text('// PRIVATE GENERATED GAME EQUATIONS. NEVER COMMIT.\n'+'\n'.join(sorted(declarations))+'\n'+'\n'.join(code)+'\n'+switch)
    a.output.with_suffix('.json').write_text(json.dumps(proof,indent=2));print('World equation roundtrips:',len(proof))
if __name__=='__main__':main()
