#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Adapt the existing translated PS equations, never decode/rewrite ALU math.
Input: private shader_math bundle and explicit material-inputs JSON.
Output: ignored src/generated/character_native.glsl + private input sidecar.
The fragment body's arithmetic text is preserved apart from resource names.
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import struct

# Per-frame shadow inputs (research/SHADOWS.md) come from map.frag's s3_frame
# block, not the static bank: the CSM rows and, since 2026-11-07, the static
# world-shadow rows WorldShadow_MatRow[0..2] of shadowWorld (the WorldShadowView
# map, research/SHADOWS.md 8; zero rows with a cleared map when its pass is off).
SHADOW_CONSTANTS = {
    'CSM_Mat_Row0[0]': 's3_frame.csm_row0[0]', 'CSM_Mat_Row0[1]': 's3_frame.csm_row0[1]',
    'CSM_Mat_Row0[2]': 's3_frame.csm_row0[2]', 'CSM_Mat_Row1': 's3_frame.csm_row1',
    'CSM_Mat_Row2': 's3_frame.csm_row2', 'g_CSMSelfBias': 's3_frame.self_bias',
    'WorldShadow_MatRow[0]': 's3_frame.world_row[0]', 'WorldShadow_MatRow[1]': 's3_frame.world_row[1]',
    'WorldShadow_MatRow[2]': 's3_frame.world_row[2]',
}
ROLES = {'i_diffuse': 0, 'i_normal': 1, 'i_specular': 2, 'i_alpha': 3, 'i_decal': 4, 'i_decal2': 5}
# The characters' `skatepark` programs (research/SHADOWS.md 10, round 13). SkaterPresEntity / ColorizedSkaterPresEntity::Update
# 0x827823D8 (vtable +0x10; CACPresEntity::Update 0x82793B70 calls it) sets `nis` while RenderMan+0x34788, else `ghost_skatepark` /
# `ghost` while the entity's +0x786, else `skatepark` (FNV-1 0x935F85F9) while RenderMan+0x34786 (the world's IsSkatePark) and
# `default` otherwise (RECOVERED). These effects have a `skatepark` technique (cull/techs.json); the hair effects and defaulthom's
# own do not change the program (no `skatepark` / the same PS). Each program reads the park far set, the projected lightmap and
# g_SelfShadowColour instead of the static world-shadow map, with its own constant register layout: the material bank keeps the
# `default` program's layout and the adapter reads every shared input by name from there (HOST adapter, no value changes).
SKATEPARK_EFFECTS = {'cac_alpha', 'cac_cloth', 'cac_cloth_ropa', 'cac_face', 'cacstamp_cloth', 'cacstamp_cloth_ropa',
                     'cacstamp_shift', 'cacstamp_skin', 'character_skin', 'defaultcharacter', 'defaultcharacter_light',
                     'defaultcharacter_ropa'}
# Park-world frame inputs of the `skatepark` programs (map.frag ShadowFrame; research/SHADOWS.md 9 / 10): the far set's rows,
# g_CSMExpBias, the world collection's shadow colours, and TheProjectedLightMapManager's transform (828101C0) of the world's
# projected lightmap. Only `skatepark` programs read these names.
PARK_CONSTANTS = {
    'CSM_Mat_Row0_Exp[0]': 's3_frame.exp_row0[0]', 'CSM_Mat_Row0_Exp[1]': 's3_frame.exp_row0[1]',
    'CSM_Mat_Row1_Exp': 's3_frame.exp_row1', 'CSM_Mat_Row2_Exp': 's3_frame.exp_row2', 'g_CSMExpBias': 's3_frame.exp_bias',
    'g_ExponentialShadowColour': 's3_frame.exp_shadow_colour', 'g_SelfShadowColour': 's3_frame.self_shadow_colour',
    'g_skateparkProjectedTransform[0]': 's3_frame.park_projected[0]', 'g_skateparkProjectedTransform[1]': 's3_frame.park_projected[1]',
}
HEADER = 32
FOG = HEADER + 1024


def program_id(name):
    # Stable across program subsets and enumeration order; zero means absent.
    value = int.from_bytes(hashlib.sha256(name.encode()).digest()[:4], 'little')
    if value == 0:
        raise ValueError('Reserved program id')
    return value


def hash_file(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def extract_body(source):
    start = source.index('void main()\n{') + len('void main()\n{')
    # This is the translator's RT alpha-test epilogue, after the native program
    # loop. The renderer already owns alpha test/output format. No game ALU cut.
    tail = re.search(r'\n    uint \w+ = bitfieldExtract\(xe_uniform_system_constants.flags, int\(16u\), int\(3u\)\);', source[start:])
    if not tail:
        raise ValueError('Unrecognized translator epilogue; refusing extraction')
    body = source[start:start + tail.start()]
    if body.count('{') != body.count('}') or 'xe_out_fragment_data_0' not in body:
        raise ValueError('Native body scope/output mismatch')
    return body


def adapt(name, meta, source, bank_meta=None):
    # bank_meta: a `skatepark` program's `default` program metadata. The material bank is laid out for the `default` program, so
    # each shared float input is read from the `default` program's register of the same name (SKATEPARK_EFFECTS above).
    body = extract_body(source)
    original_body = body
    substitutions = {
        'xe_uniform_float_constants.float_constants': 'c',
        'xe_uniform_fetch_constants.fetch_constants': 'fetch',
        'xe_uniform_system_constants.texture_swizzled_signs': 'signs',
        'xe_out_fragment_data_0': 'native_out',
        'sampler2DArray(': 'sampler2D(',
        'textureGrad(': 's3_texture_grad(',
        'textureLod(': 's3_texture_lod(',
    }
    for old, new in substitutions.items():
        body = body.replace(old, new)
    body = re.sub(r'xe_in_interpolator_(\d+)\b', r'inputs[\1]', body)
    # The world's projected lightmap is stored like the package textures (rows flipped, viewer/src/retail_world.cpp): its fetches
    # flip V back (s3_projected_grad / _lod in map.frag), a resource-coordinate bridge outside the copied ALU.
    projected_rewrites = []
    for tf, role in {t['fetch']: t['name'] for t in meta['textures']}.items():
        if role != 'skateparkProjectedLightmap':
            continue
        for token in dict.fromkeys(re.findall(r'\bxe_texture' + str(tf) + r'_\w+', body)):
            for op in ('grad', 'lod'):
                old, new = f's3_texture_{op}(sampler2D({token},', f's3_projected_{op}(sampler2D({token},'
                if old in body:
                    body = body.replace(old, new)
                    projected_rewrites.append((old, new))
    recovered = re.sub(r'inputs\[(\d+)\]', r'xe_in_interpolator_\1', body)
    for old, new in reversed(projected_rewrites):
        recovered = recovered.replace(new, old)
    for old, new in reversed(list(substitutions.items())):
        recovered = re.sub(r'\b' + re.escape(new) + (r'\b' if new[-1].isalnum() else ''), lambda _: old, recovered)
    if recovered != original_body:
        raise ValueError(f'{name}: resource rewrite changed the equation body')
    if 'xe_uniform_' in body or set(re.findall(r'\bgl_\w+',body))-{'gl_SampleMask'}:
        raise ValueError(f'{name}: unsupported host dependency in native body')
    # Resource aliasing is deliberately separate from all copied expressions.
    bindings = {t['fetch']: t['name'] for t in meta['textures']}
    aliases = []
    for token in dict.fromkeys(re.findall(r'\bxe_texture\d+_\w+', body)):
        tf = int(re.match(r'xe_texture(\d+)_', token)[1])
        role = bindings[tf]
        if role == 'shadowAtlasDepth':
            aliases.append(f'#define {token} shadow_atlas_depth // per-frame CSM atlas (research/SHADOWS.md)')
        elif role == 'shadowWorld':
            aliases.append(f'#define {token} shadow_world_depth // static world-shadow map (research/SHADOWS.md 8)')
        elif role == 'shadowAtlasExponential':
            aliases.append(f'#define {token} shadow_atlas_exp // park far set (research/SHADOWS.md 9)')
        elif role == 'skateparkProjectedLightmap':
            aliases.append(f'#define {token} textures[nonuniformEXT(s3_frame.park_flags.y)] // the world\'s projected lightmap (research/SHADOWS.md 10)')
        elif role in ROLES:
            aliases.append(f'#define {token} textures[nonuniformEXT(s3_native_texture(profile, {ROLES[role]}))]')
        else:
            raise ValueError(f'{name}: unsupported texture role {role}')
    for token in dict.fromkeys(re.findall(r'\bxe_sampler\d+_\w+', body)):
        tf = int(re.match(r'xe_sampler(\d+)_', token)[1])
        # `skatepark` programs (character_skin 0x82CC2148, RECOVERED): shadowAtlasExponential id 2 = 8307E028 (linear, BORDER, white
        # border) = map.frag binding 13; skateparkProjectedLightmap id 1 = 8307E034 (D3DTADDRESS_CLAMP) = the lightmap sampler.
        role = bindings.get(tf, '')
        sampler = ('shadow_exp_sampler' if role == 'shadowAtlasExponential' else 'samplers[1]' if role == 'skateparkProjectedLightmap'
                   else 'shadow_point_sampler' if role.startswith('shadow') else 'samplers[0]')
        aliases.append(f'#define {token} {sampler}')
    count = max(c['packed'] for c in meta['float_constants']) + 1
    setup = [f'vec4 s3_ps_{name}(uint profile, vec4 inputs[16]) {{', '    vec4 native_out;',
             f'    vec4 c[{count}];', '    uvec4 fetch[48]; uvec4 signs[2];',
             '    for(int i=0;i<48;++i)fetch[i]=uvec4(0); signs[0]=signs[1]=uvec4(0);']
    bank_guest = None if bank_meta is None else {c['name']: c['guest'] for c in bank_meta['float_constants'] if 'literal_words' not in c}
    for c in meta['float_constants']:
        expression = 's3_native_constant(profile, ' + str(c['guest']) + ')'
        if 'literal_words' in c:
            expression = 'uintBitsToFloat(uvec4(' + ','.join('0x'+w+'u' for w in c['literal_words']) + '))'
        elif c['name'] in SHADOW_CONSTANTS or c['name'] in PARK_CONSTANTS:
            pass
        elif bank_guest is not None:
            if c['name'] not in bank_guest:
                raise ValueError(f'{name}: {c["name"]} has no register in the default program\'s bank')
            expression = 's3_native_constant(profile, ' + str(bank_guest[c['name']]) + ')'
        expression = SHADOW_CONSTANTS.get(c['name'], PARK_CONSTANTS.get(c['name'], expression))
        setup.append(f'    c[{c["packed"]}]={expression};')
        if c['name'] == 'g_vViewPos':
            setup.append(f'    c[{c["packed"]}].xyz=pc.camera_position.xyz;')
        if c['name'] == 'g_charattributes[2]':
            setup.append(f'    c[{c["packed"]}].z=uintBitsToFloat(pc.extra.z)*uintBitsToFloat(pc.extra.y); // 827F0E30..48: same frame exposure as g_envattributes[2].x')
    for tf, role in sorted(bindings.items()):
        if role == 'shadowAtlasDepth':
            image = 'shadow_atlas_depth'
        elif role == 'shadowWorld':
            image = 'shadow_world_depth'
        elif role == 'shadowAtlasExponential':
            image = 'shadow_atlas_exp'
        elif role == 'skateparkProjectedLightmap':
            image = 'textures[nonuniformEXT(s3_frame.park_flags.y)]'
        elif role.startswith('shadow'):
            image = 'textures[nonuniformEXT(0u)]'
        else:
            image = f'textures[nonuniformEXT(s3_native_texture(profile, {ROLES[role]}))]'
        index, component = divmod(tf * 6 + 2, 4)
        setup += [f'    {{ ivec2 size=textureSize(sampler2D({image},samplers[0]),0);',
                  f'      fetch[{index}][{component}]=uint(size.x-1)|(uint(size.y-1)<<13); }}']
    code = '\n'.join(aliases + setup) + body + '\n    return native_out;\n}\n'
    code += '\n'.join('#undef ' + x.split()[1] for x in aliases) + '\n'
    declarations = '\n'.join(line for line in source.splitlines() if line.startswith('spirv_instruction('))
    proof = {'program': name, 'raw_glsl_sha256': hashlib.sha256(source.encode()).hexdigest(),
             'native_body_sha256': hashlib.sha256(extract_body(source).encode()).hexdigest(),
             'equation_roundtrip_exact': True,
             'resource_substitutions_only': True, 'host_rt_epilogue_removed': True}
    return declarations, code, proof


def make_bank(material, data, meta, program_id):
    # NaN marks an unbound register. Only declared runtime inputs/literals below
    # are populated; missing input names are rejected, not silently zero-filled.
    words = [0] * HEADER + [0x7fc00000] * 1024 + [0] * 8
    words[7], words[8], words[9] = program_id, 0x53334e31, 15
    words[11] = int(meta.get('program') in ('cac_hair_defaultPS','cac_hair_ropa_defaultPS','defaulthair_defaultPS','defaulthair_ropa_defaultPS'))
    for texture in meta['textures']:
        role = texture['name']
        if role in ROLES:
            words[10] |= 1 << ROLES[role]
            if role not in ('i_diffuse','i_decal','i_decal2') and role[2:] not in material['decoded_textures_rgba']:
                raise ValueError('Missing native texture '+role+' for '+material['slot'])
    def put(index, values):
        for k, value in enumerate(values):
            words[index*4+HEADER+k] = struct.unpack('<I', struct.pack('<f', value))[0]
    globals_ = data['g_charattributes_default']['rows']
    sh = data['default_sh']['rows']
    sun = data['authored_sun']['normalized_direction']
    for c in meta['constants']:
        if c['set'] != 2:
            continue
        name, index, count = c['name'], c['index'], c['count']
        # Optional scene binding metadata; register+1 reserves zero for absent.
        if name == 'g_vLightDir': words[16] = index + 1
        if name == 'i_shmult': words[17], words[18] = index + 1, count
        if name == 'm_params':
            rows = material['m_params'][:count]
        elif name == 'g_charattributes':
            rows = [r['value'] for r in globals_[:count]]
        elif name == 'g_vLightDir':
            rows = [sun + [0]]
        elif name == 'g_vViewPos':
            rows = [[0,0,0,0]] # replaced from the live camera in GLSL
        elif name == 'i_shmult':
            rows = [r['value']+[0] for r in sh[:count]] # explicit authored-default SH input; instance producer unresolved
        elif name == 'i_params':
            rows = [[1,0,0,0]] # explicit full-opacity, no live CAC decal overlay
        elif name.startswith('i_modulateColor'):
            rows = [material['instance_modulate_colors'][int(name.removeprefix('i_modulateColor'))-1]]
        elif name.startswith(('CSM_', 'WorldShadow_', 'g_CSM')):
            rows = [[0,0,0,0] for _ in range(count)] # unused bank slots: s3_frame values replace them in GLSL
        else:
            raise ValueError('Unbound native float input '+name)
        if len(rows)!=count:
            raise ValueError('Incomplete input '+name)
        for k, row in enumerate(rows): put(index+k,row)
    fog = data['authored_sun']['native_sky_environment']['fog_frame']
    for k, value in enumerate(fog['ramp']+fog['colour']):
        words[FOG+k] = struct.unpack('<I',struct.pack('<f',value))[0]
    return words


# The character effects whose `default` pixel programs make character_native.glsl (with their `skatepark` programs,
# SKATEPARK_EFFECTS): every effect the default skater, Create-A-Skater parts, pros and pedestrians draw with (the private
# inputs' materials plus --extra-programs gave exactly these 16). The build makes the include from your own
# shaders_final.big with this list (tools/setup/generate_native_shaders.py): no private inputs.
CHARACTER_EFFECTS = ('cac_alpha', 'cac_cloth', 'cac_cloth_ropa', 'cac_face', 'cac_hair', 'cac_hair_ropa', 'cacstamp_cloth',
                     'cacstamp_cloth_ropa', 'cacstamp_shift', 'cacstamp_skin', 'character_skin', 'defaultcharacter',
                     'defaultcharacter_light', 'defaultcharacter_ropa', 'defaulthair', 'defaulthair_ropa')
DEFAULT_PROGRAMS = sorted(e + '_defaultPS' for e in CHARACTER_EFFECTS)
PROGRAMS = DEFAULT_PROGRAMS + sorted(e + '_skateparkPS' for e in SKATEPARK_EFFECTS)  # what shader_math must translate


def program_include(bundle, programs):
    """The include's text for `programs` (sorted `_defaultPS` names) from a shader_math bundle, with each program's
    bindings (metas) and the adapter's proof records."""
    if len({program_id(name) for name in programs}) != len(programs):
        raise ValueError('Program id collision')
    code=[];intrinsics=set();proof=[];metas={}
    for name in programs:
        meta=json.loads((bundle/(name+'.bindings.json')).read_text());metas[name]=meta
        declaration,body,record=adapt(name,meta,(bundle/(name+'.glsl')).read_text())
        intrinsics.update(declaration.splitlines());code.append(body);proof.append(record)
    # The `skatepark` program of every translated effect that has one (SKATEPARK_EFFECTS): its own body, the bank of the
    # material's `default` program (register remap by name). Not in metas: banks and --programs-meta keep the `default` layouts.
    park={}
    for name in programs:
        effect=name.removesuffix('_defaultPS')
        if effect not in SKATEPARK_EFFECTS:continue
        park_name=effect+'_skateparkPS'
        if program_id(park_name) in {program_id(n) for n in programs}|{program_id(n) for n in park.values()}:raise ValueError('Program id collision')
        meta=json.loads((bundle/(park_name+'.bindings.json')).read_text())
        declaration,body,record=adapt(park_name,meta,(bundle/(park_name+'.glsl')).read_text(),bank_meta=metas[name])
        intrinsics.update(declaration.splitlines());code.append(body);proof.append(record);park[name]=park_name
    dispatch=['vec4 s3_native_character_program(uint program, uint profile, vec4 inputs[16]) {', '    switch(program) {']
    for name in programs:dispatch.append(f'    case {program_id(name)}u:return s3_ps_{name}(profile,inputs);')
    for name in park.values():dispatch.append(f'    case {program_id(name)}u:return s3_ps_{name}(profile,inputs);')
    dispatch+=['    default:return vec4(1,0,1,1); // invalid private profile, visibly rejected', '    }','}']
    dispatch+=['vec4 s3_native_character(uint profile, vec4 inputs[16]) { return s3_native_character_program(s3_native_word(profile,7),profile,inputs); }']
    # A material's `skatepark` program (word 7 = its `default` program); the program itself without one (hair, defaulthom).
    dispatch+=['uint s3_native_character_skatepark(uint program) {', '    switch(program) {']
    for name,park_name in park.items():dispatch.append(f'    case {program_id(name)}u:return {program_id(park_name)}u;')
    dispatch+=['    default:return program;', '    }','}']
    text='// PRIVATE GENERATED GAME SHADER EQUATIONS. NEVER COMMIT.\n'+ '\n'.join(sorted(intrinsics))+ '\n'+'\n'.join(code)+'\n'+'\n'.join(dispatch)+'\n'
    return text,metas,proof


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('bundle',type=Path);p.add_argument('inputs',type=Path)
    p.add_argument('include',type=Path);p.add_argument('sidecar',type=Path)
    p.add_argument('--program-inputs',type=Path,action='append',default=[],help='Additional material inputs whose programs must remain in the shared include')
    # Create-A-Skater parts use more effects than the default skater; tools/cas/cas_build.py makes their banks from --programs-meta.
    p.add_argument('--extra-programs',default='',help='comma-separated effects (cac_alpha,...) to translate as well')
    p.add_argument('--programs-meta',type=Path,help='private JSON of every translated program bindings (for per-part banks)')
    a=p.parse_args();data=json.loads(a.inputs.read_text())
    if a.sidecar.with_suffix('.json').resolve() in {path.resolve() for path in [a.inputs]+a.program_inputs}:
        raise ValueError('Sidecar report would overwrite material inputs; use a distinct *.inputs.json filename')
    program_materials=data['materials']+ [m for path in a.program_inputs for m in json.loads(path.read_text())['materials']]
    programs=sorted({m['effect']+'_defaultPS' for m in program_materials}|{e+'_defaultPS' for e in a.extra_programs.split(',') if e})
    if a.programs_meta and 'private' not in a.programs_meta.resolve().parts:
        raise ValueError('Program metadata must stay private')
    if a.sidecar.exists():raise ValueError('Refusing existing sidecar')
    if a.include.resolve().parent.parts[-2:] != ('src','generated') or a.include.suffix != '.glsl':
        raise ValueError('Game shader code must stay in src/generated/*.glsl')
    if 'private' not in a.sidecar.resolve().parts or a.sidecar.suffix != '.s3matx':
        raise ValueError('Input sidecar must stay private')
    if len({program_id(name) for name in programs}) != len(programs):
        raise ValueError('Program id collision')
    text,metas,proof=program_include(a.bundle,programs)
    from PIL import Image  # only the character sidecar needs Pillow; importing this module for extract_body must not
    a.include.parent.mkdir(parents=True,exist_ok=True)
    entries=[]
    for material in data['materials']:
        slot=material['slot'];name='Retail_'+slot;program=material['effect']+'_defaultPS'
        bank=make_bank(material,data,metas[program],program_id(program))
        entries.append((name,4,Image.frombytes('RGBA',(len(bank),1),struct.pack('<'+'I'*len(bank),*bank))))
        # Original diffuse is squared by the PS BEFORE instance color modulation.
        # Baking tint into RGBA8 first both squares the tint and quantizes it.
        for role,kind in [('diffuse',5),('normal',6),('specular',7),('alpha',8)]:
            source=material['decoded_textures_rgba'].get(role)
            if source:
                path=Path(source['decoded_png'].replace('\\\\','\\'))
                if hash_file(path).lower()!=source['sha256'].lower():raise ValueError('Texture hash changed')
                entries.append((name,kind,Image.open(path).convert('RGBA')))
        for role,kind in [('decal',9),('decal2',10)]:
            source=material['decoded_textures_rgba'].get(role)
            if source:
                path=Path(source['decoded_png'])
                if hash_file(path).lower()!=source['sha256'].lower():raise ValueError('Texture hash changed')
                entries.append((name,kind,Image.open(path).convert('RGBA')))
            else:entries.append((name,kind,Image.new('RGBA',(1,1),(0,0,0,0))))
    a.sidecar.parent.mkdir(parents=True,exist_ok=True)
    a.include.write_text(text)
    with a.sidecar.open('wb') as out:
        out.write(b'S3MATX01'+struct.pack('<I',len(entries)))
        for name,kind,image in entries:
            raw=name.encode();pixels=image.tobytes();out.write(struct.pack('<H',len(raw))+raw+struct.pack('<IIII',kind,image.width,image.height,len(pixels))+pixels)
    report={'schema':1,'source_inputs_sha256':hash_file(a.inputs),'programs':proof,'include_sha256':hash_file(a.include),'sidecar_sha256':hash_file(a.sidecar),
            'adapter_gaps':['S3 recipe RGB recovered; same-name base/highlight upload mapping follows Skate 2 reference, S3 CPU writer pending','CAC decal producers not recovered','full-opacity instance input','authored-default SH; per-instance producer unverified','CSM atlas and rows per frame from the TU3 fitter; static world-shadow map and rows per frame (WorldShadowView port, HOST caster blocks)','host tangent basis until native vertex layout recovered','host repeat/aniso sampler; native sampler and fetch state not verified','default character exposure; native per-frame tone-map writer pending']}
    a.sidecar.with_suffix('.json').write_text(json.dumps(report,indent=2)+'\n')
    if a.programs_meta:
        a.programs_meta.write_text(json.dumps({'schema':1,'include_sha256':report['include_sha256'],'programs':metas})+'\n')
    print('NATIVE_CHARACTER',len(programs),'original pixel programs;',len(entries),'sidecar entries')


if __name__=='__main__':main()
