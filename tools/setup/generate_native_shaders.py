#!/usr/bin/env python3
"""Build step: the native world, shadow and character shader equations from your own shaders_final.big.

  python -B tools/setup/generate_native_shaders.py DATA_DIR TRANSLATOR OUT_DIR

DATA_DIR    the retail data folder that holds big/shaders_final.big (skate 3 files/prepared/game/data)
TRANSLATOR  skate3_xenos_translate (built from renderer/, the vendored ReXGlue/Xenia translator)
OUT_DIR     a build folder's generated/ (git-ignored); gets world_native.glsl/.json, shadow_native.glsl/.json,
            character_native.glsl (the skaters' and pedestrians' pixel programs) and
            shader-math/ (the translated programs)

Runs tools/shader_math.py over only the programs the two generators read, then tools/generate_world_shader.py and
tools/generate_shadow_shader.py. CMake runs this whenever one of those scripts, the translator or the archive changes
(renderer/CMakeLists.txt), so the shaders can never go stale after a merge. Needs the Vulkan SDK's spirv-cross,
spirv-dis and spirv-val (VULKAN_SDK); no Python packages. research/DEV_SETUP.md.
"""
from __future__ import annotations

import shutil
import subprocess
import sys
from pathlib import Path

TOOLS = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(TOOLS))
import generate_character_shader  # noqa: E402
import generate_shadow_shader  # noqa: E402
import generate_world_shader  # noqa: E402


def run(cmd: list[str]) -> None:
    proc = subprocess.run(cmd, capture_output=True, text=True)
    if proc.returncode != 0:
        sys.stderr.write(proc.stdout[-4000:] + proc.stderr[-4000:])
        raise SystemExit(f"generate_native_shaders: {Path(cmd[2]).name} failed (exit {proc.returncode})")


def main() -> int:
    if len(sys.argv) != 4:
        raise SystemExit(__doc__)
    data, translator, out = (Path(a).resolve() for a in sys.argv[1:])
    if out.name != "generated":
        raise SystemExit("OUT_DIR must be a folder named generated (a build folder's, git-ignored)")
    bundle = out / "shader-math"
    if bundle.exists():
        shutil.rmtree(bundle)
    out.mkdir(parents=True, exist_ok=True)
    programs = list(dict.fromkeys(generate_world_shader.PROGRAMS + generate_shadow_shader.PROGRAMS + generate_character_shader.PROGRAMS))
    cmd = [sys.executable, "-B", str(TOOLS / "shader_math.py"), str(data), "--out", str(bundle), "--translator", str(translator)]
    for p in programs:
        cmd += ["--program", p]
    run(cmd)
    run([sys.executable, "-B", str(TOOLS / "generate_world_shader.py"), str(bundle), str(out / "world_native.glsl")])
    run([sys.executable, "-B", str(TOOLS / "generate_shadow_shader.py"), str(bundle), str(out / "shadow_native.glsl")])
    # the characters' programs: only the include (the old private path also made a material sidecar from private inputs)
    text, _, _ = generate_character_shader.program_include(bundle, generate_character_shader.DEFAULT_PROGRAMS)
    (out / "character_native.glsl").write_text(text)
    print(f"NATIVE_SHADERS {len(programs)} programs -> world_native.glsl, shadow_native.glsl, character_native.glsl")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
