#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Adapt the translated TU3 shadow blur/convert pixel programs (never rewrite ALU).
Input: the private shader_math bundle. Output: ignored src/generated/shadow_native.glsl.
Programs: shadow_hblur_5PS, shadow_vblur_5PS, shadow_hblur_3PS, shadow_vblur_3PS,
shadow_convert_format (research/SHADOWS.md section 4), and the park far set's
log-space blurs shadow_hblur_exp_5PS, shadow_vblur_exp_5PS, shadow_hblur_exp_3PS,
shadow_vblur_exp_3PS (section 9; techniques 0xF279726B / 0x72BD0AB1 / 0x44A821D9 /
0xEB398EE3 of the shadow effect, PS 83084BE4..83084BF0). As for the character
programs, only resource names change; the equation body round-trips exactly.
"""
import argparse
import hashlib
import json
from pathlib import Path
import re

from generate_character_shader import extract_body

PROGRAMS = ['shadow_hblur_5PS', 'shadow_vblur_5PS', 'shadow_hblur_3PS', 'shadow_vblur_3PS', 'shadow_convert_format',
            'shadow_hblur_exp_5PS', 'shadow_vblur_exp_5PS', 'shadow_hblur_exp_3PS', 'shadow_vblur_exp_3PS']
SOURCES = {'f_hBlurSampler', 'f_vBlurSampler'}


def adapt(name, meta, source):
    body = extract_body(source)
    original = body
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
    recovered = re.sub(r'inputs\[(\d+)\]', r'xe_in_interpolator_\1', body)
    for old, new in reversed(list(substitutions.items())):
        recovered = re.sub(r'\b' + re.escape(new) + (r'\b' if new[-1].isalnum() else ''), lambda _: old, recovered)
    if recovered != original:
        raise ValueError(f'{name}: resource rewrite changed the equation body')
    if 'xe_uniform_' in body or set(re.findall(r'\bgl_\w+', body)) - {'gl_SampleMask'}:
        raise ValueError(f'{name}: unsupported host dependency in native body')
    bindings = {t['fetch']: t['name'] for t in meta['textures']}
    if set(bindings.values()) - SOURCES or len(bindings) != 1:
        raise ValueError(f'{name}: unexpected texture inputs {bindings}')
    aliases = []
    for token in dict.fromkeys(re.findall(r'\bxe_texture\d+_\w+', body)):
        aliases.append(f'#define {token} shadow_source')
    for token in dict.fromkeys(re.findall(r'\bxe_sampler\d+_\w+', body)):
        aliases.append(f'#define {token} shadow_point')
    count = max(c['packed'] for c in meta['float_constants']) + 1
    function = 's3_shadow_' + name
    setup = [f'vec4 {function}(vec4 inputs[16], vec4 blur_weights, vec4 exp_bias) {{', '    vec4 native_out;',
             f'    vec4 c[{count}];', '    uvec4 fetch[48]; uvec4 signs[2];',
             '    for(int i=0;i<48;++i)fetch[i]=uvec4(0); signs[0]=signs[1]=uvec4(0);']
    for c in meta['float_constants']:
        if 'literal_words' in c:
            expression = 'uintBitsToFloat(uvec4(' + ','.join('0x' + w + 'u' for w in c['literal_words']) + '))'
        elif c['name'] == 'i_blurWeights':
            expression = 'blur_weights'
        elif c['name'] == 'g_CSMExpBias':  # S+224 (827FFFB0; csm_park_edit), the device parameter 0xD44C91A4 (827FDAE8)
            expression = 'exp_bias'
        else:
            raise ValueError(f'{name}: unbound constant {c["name"]}')
        setup.append(f'    c[{c["packed"]}]={expression};')
    for tf in sorted(bindings):
        index, component = divmod(tf * 6 + 2, 4)
        setup += ['    { ivec2 size=textureSize(sampler2D(shadow_source,shadow_point),0);',
                  f'      fetch[{index}][{component}]=uint(size.x-1)|(uint(size.y-1)<<13); }}']
    code = '\n'.join(aliases + setup) + body + '\n    return native_out;\n}\n'
    code += '\n'.join('#undef ' + x.split()[1] for x in aliases) + '\n'
    declarations = '\n'.join(line for line in source.splitlines() if line.startswith('spirv_instruction('))
    proof = {'program': name, 'raw_glsl_sha256': hashlib.sha256(source.encode()).hexdigest(),
             'native_body_sha256': hashlib.sha256(original.encode()).hexdigest(),
             'equation_roundtrip_exact': True, 'resource_substitutions_only': True, 'host_rt_epilogue_removed': True}
    return declarations, code, proof


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('bundle', type=Path)
    p.add_argument('include', type=Path)
    a = p.parse_args()
    if a.include.resolve().parent.name != 'generated' or a.include.suffix != '.glsl':
        raise ValueError('Game shader code must stay in an ignored generated/*.glsl (a build folder or src/generated)')
    intrinsics, code, proof = set(), [], []
    for name in PROGRAMS:
        meta = json.loads((a.bundle / (name + '.bindings.json')).read_text())
        declaration, body, record = adapt(name, meta, (a.bundle / (name + '.glsl')).read_text())
        intrinsics.update(declaration.splitlines())
        code.append(body)
        proof.append(record)
    a.include.parent.mkdir(parents=True, exist_ok=True)
    a.include.write_text('// PRIVATE GENERATED GAME SHADER EQUATIONS. NEVER COMMIT.\n' + '\n'.join(sorted(intrinsics)) + '\n' + '\n'.join(code))
    report = {'schema': 1, 'programs': proof, 'include_sha256': hashlib.sha256(a.include.read_bytes()).hexdigest(),
              'adapter_gaps': ['HOST quad VS replaces shadow_quadTransformVS (vertex fetch formats unrecovered)',
                               'HOST alias pass rebuilds the D24S8-as-8888 view from depth + stencil',
                               'point/clamp sampler INFERRED (offset taps need unfiltered texels)']}
    a.include.with_suffix('.json').write_text(json.dumps(report, indent=2) + '\n')
    print('NATIVE_SHADOW', len(PROGRAMS), 'original pixel programs')


if __name__ == '__main__':
    main()
