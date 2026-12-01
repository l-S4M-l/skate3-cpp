#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Read owned Xenos shader math using the existing ReXGlue/Xenia translator.
No game code is embedded. Generated output must stay outside this repository.
"""
import argparse
from datetime import datetime, timezone
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import struct
import sys
import tempfile

REPO = Path(__file__).resolve().parents[1]


def sha(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def identifier(name):
    return re.sub(r"[^A-Za-z0-9_]", "_", name)


def external_output(path, repo=REPO):
    path, repo = Path(path).resolve(), Path(repo).resolve()
    # Inside the repository only within a CMake build folder (ignored by git): the build generates
    # the native shaders itself (tools/setup/generate_native_shaders.py, research/DEV_SETUP.md).
    in_build = any((parent / "CMakeCache.txt").is_file() for parent in path.parents)
    if (path == repo or repo in path.parents) and not in_build:
        raise ValueError("Game-derived math must be written OUTSIDE the repository (or in a CMake build folder)")
    return path


def annotated_listing(text, metadata):
    constants = {str(c["guest"]): c["name"] for c in metadata["float_constants"]}
    samplers = {str(c["index"] + i): c["name"] for c in metadata["constants"]
                if c["set"] == 3 for i in range(max(1, c["count"]))}
    lines = []
    for line in text.splitlines():
        names = []
        for prefix, mapping in (("c", constants), ("tf", samplers)):
            for number in dict.fromkeys(re.findall(r"(?<![A-Za-z0-9_])" + prefix + r"(\d+)\b", line)):
                if number in mapping:
                    names.append(f"{prefix}{number} = {mapping[number]}")
        lines.append(line + ("  // " + "; ".join(names) if names else ""))
    return "\n".join(lines) + "\n"


def named_glsl(text, metadata):
    """Only rename direct packed-constant reads via reversible preprocessor aliases.
    No expressions, order, literals, branches or texture operations are changed.
    Dynamic constant addressing deliberately stays unmodified.
    """
    constants = {c["packed"]: c for c in metadata["float_constants"]}
    used = {}

    def replace(match):
        packed = int(match[1])
        if packed not in constants:
            raise ValueError(f"GLSL reads packed constant {packed} absent from metadata")
        c = constants[packed]
        name = identifier(c["name"] if c["name"] != "?" else "unknown") + f"_c{c['guest']}"
        used[name] = match[0]
        return name

    body = re.sub(r"\bxe_uniform_float_constants\.float_constants\[(\d+)\]", replace, text)
    aliases = "\n// CTAB aliases only; raw GLSL and native Xenos listing are retained.\n"
    aliases += "".join(f"#define {name} {value}\n" for name, value in used.items())
    # Macros may name uniforms declared later. Keep #version as the first line.
    first_line, separator, rest = body.partition("\n")
    if not first_line.startswith("#version"):
        raise ValueError("Expected SPIRV-Cross GLSL #version header")
    return first_line + separator + aliases + rest, used


def executable(name, explicit=None):
    if explicit:
        path = Path(explicit).resolve()
        if not path.is_file():
            raise ValueError(f"Missing executable: {path}")
        return str(path)
    found = shutil.which(name)
    if found:
        return found
    sdk = os.environ.get("VULKAN_SDK")
    if sdk:
        path = Path(sdk) / "Bin" / (name + ".exe")
        if path.is_file():
            return str(path)
    raise ValueError(f"Cannot find {name}; put the Vulkan SDK Bin directory on PATH")


def run(command, log=None):
    result = subprocess.run(list(map(str, command)), capture_output=True, text=True,
                            encoding="utf-8", errors="replace", shell=False)
    if log:
        Path(log).write_text(result.stdout + result.stderr, encoding="utf-8")
    if result.returncode:
        raise RuntimeError(f"exit {result.returncode}: {command[0]}\n{result.stderr[-2000:]}\n{result.stdout[-1000:]}")
    return result.stdout


def program_report(out, metadata, outputs):
    name = metadata["program"]
    lines = [f"# {name}", "", "PRIVATE game-derived analysis; do not commit or redistribute.", "",
             "Start with the **named Xenos listing** for compact original operations and the",
             "**named GLSL** for explicit translated equations. Raw versions preserve the",
             "unannotated outputs. CTAB names are original; alias suffixes identify guest registers.", "",
             "## Files", ""]
    lines += [f"- [{Path(p).name}]({Path(p).name})" for p in outputs]
    if metadata["vertex_fetch_placeholders"]:
        lines += ["", "**UNPATCHED VERTEX FETCHES:** input formats/strides are placeholders.",
                  "The instruction listing is real, but translated vertex input decoding needs",
                  "the actual mesh declaration before it is usable as the game's vertex shader."]
    lines += ["", "## Float registers", "", "| Guest | Packed | Original name | Literal words | Literal float values |",
              "| --- | --- | --- | --- | --- |"]
    for c in metadata["float_constants"]:
        words = " ".join(c.get("literal_words", []))
        values = ", ".join(format(struct.unpack(">f", bytes.fromhex(word))[0], ".9g") for word in c.get("literal_words", []))
        lines.append(f"| c{c['guest']} | {c['packed']} | {c['name']} | {words} | {values} |")
    lines += ["", "## Original CTAB constants", "", "Set0=boolean,1=int4,2=float4,3=sampler. Runtime values are not recovered by disassembly.", "",
              "| Name | Set | Register | Count |", "| --- | --- | --- | --- |"]
    for c in metadata["constants"]:
        lines.append(f"| {c['name']} | {c['set']} | {c['index']} | {c['count']} |")
    lines += ["", "## Texture bindings", "", "| SPIR-V binding | Guest fetch | CTAB name | Dimension | Signed |",
              "| --- | --- | --- | --- | --- |"]
    for t in metadata["textures"]:
        lines.append(f"| {t['binding']} | tf{t['fetch']} | {t['name']} | {t['dimension']} | {t['signed']} |")
    lines += ["", "## Interpretation limits", "",
              "This is compiled shader math translated by ReXGlue/Xenia, not recovered original",
              "HLSL source. Runtime float/bool/fetch constants, interpolators, textures, samplers,",
              "pass selection and render state must still come from the game. Shader literals",
              "are reported separately; missing runtime values are never replaced with guesses.",
              "SPIR-V validation checks module legality, not Xbox arithmetic or frame parity.",
              "GLSL includes translator support for Xenos texture formats and numeric behavior.",
              "Do not remove that machinery as if it were material math without checking it.", ""]
    (out / f"{name}.md").write_text("\n".join(lines), encoding="utf-8")


def export_program(out, metadata_path, tools):
    metadata = json.loads(metadata_path.read_text(encoding="utf-8"))
    name = metadata["program"]
    if not re.fullmatch(r"[A-Za-z0-9_.-]+", name) or name in (".", ".."):
        raise ValueError("Unsafe program name")
    base = out / name
    spv = base.with_suffix(base.suffix + ".spv")
    glsl = Path(str(base) + ".glsl")
    reflection = Path(str(base) + ".reflect.json")
    assembly = Path(str(base) + ".spvasm")
    run([tools["spirv-val"], "--target-env", "vulkan1.3", "--scalar-block-layout", spv], Path(str(base) + ".validation.txt"))
    run([tools["spirv-cross"], spv, "--vulkan-semantics", "--version", "450", "--output", glsl])
    run([tools["spirv-cross"], spv, "--reflect", "--output", reflection])
    run([tools["spirv-dis"], spv, "--no-color", "-o", assembly])
    raw = glsl.read_text(encoding="utf-8")
    named, aliases = named_glsl(raw, metadata)
    prelude = "\n// CTAB aliases only; raw GLSL and native Xenos listing are retained.\n"
    prelude += "".join(f"#define {name} {value}\n" for name, value in aliases.items())
    restored = named.replace(prelude, "", 1)
    for alias, expression in aliases.items():
        restored = re.sub(r"\b" + re.escape(alias) + r"\b", lambda _, value=expression: value, restored)
    if restored != raw:
        raise ValueError("Naming annotations failed exact raw-math roundtrip")
    named_path = Path(str(base) + ".named.glsl")
    named_path.write_text(named, encoding="utf-8")
    native = Path(str(base) + ".xenos.txt")
    named_native = Path(str(base) + ".named.xenos.txt")
    named_native.write_text(annotated_listing(native.read_text(encoding="utf-8"), metadata), encoding="utf-8")
    outputs = [named_native, named_path, native, glsl, spv, assembly, reflection, metadata_path]
    program_report(out, metadata, outputs)
    return {"program": name, "stage": metadata["stage"], "status": "validated",
            "vertex_fetch_placeholders": metadata["vertex_fetch_placeholders"],
            "ucode_fnv1a64": metadata["ucode_fnv1a64"], "named_constants": len(aliases),
            "naming_roundtrip_verified": True,
            "outputs": {p.name: sha(p) for p in outputs}}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("data", type=Path, help="owned data root containing big/shaders_final.big")
    selection = parser.add_mutually_exclusive_group(required=True)
    selection.add_argument("--program", action="append", help="exact program name; repeat for multiple programs")
    selection.add_argument("--all", action="store_true")
    parser.add_argument("--out", type=Path, help="NEW directory outside this repository; default is timestamped system temp")
    parser.add_argument("--translator", type=Path)
    args = parser.parse_args()
    archive = args.data.resolve() / "big/shaders_final.big"
    if not archive.is_file():
        raise ValueError(f"Missing owned archive: {archive}")
    translator = args.translator or REPO / "build-vulkan-debug/viewer/renderer/Release/skate3_xenos_translate.exe"
    tools = {name: executable(name) for name in ("spirv-cross", "spirv-dis", "spirv-val")}
    tools["translator"] = executable("skate3_xenos_translate", translator)
    stamp = datetime.now(timezone.utc).strftime("%Y%m%d-%H%M%S-%f")
    out = external_output(args.out or Path(tempfile.gettempdir()) / "skate3-cpp/shader-math" / stamp)
    out.mkdir(parents=True, exist_ok=False)
    selection_args = ["--all"] if args.all else list(dict.fromkeys(args.program))
    manifest = {"schema": 1, "created_utc": stamp, "archive_sha256": sha(archive), "exporter_sha256": sha(__file__),
                "tools": {k: {"path": v, "sha256": sha(v)} for k, v in tools.items()},
                "programs": [], "errors": []}
    for program in selection_args:
        try:
            log = out / ("translation.log" if program == "--all" else program + ".translation.log")
            if program != "--all" and not re.fullmatch(r"[A-Za-z0-9_.-]+", program):
                raise ValueError("Unsafe program name")
            run([tools["translator"], args.data.resolve(), program, "--out", out], log)
        except (ValueError, RuntimeError) as error:
            manifest["errors"].append(str(error))
    for metadata_path in sorted(out.glob("*.bindings.json")):
        try:
            record = export_program(out, metadata_path, tools)
            manifest["programs"].append(record)
            if len(manifest["programs"]) % 25 == 0:
                print(f"Read/validated {len(manifest['programs'])} programs", flush=True)
        except (ValueError, RuntimeError, OSError) as error:
            manifest["errors"].append(f"{metadata_path.stem}: {error}")
            print(f"FAILED {metadata_path.stem}: {error}", flush=True)
    if not manifest["programs"] and not manifest["errors"]:
        manifest["errors"].append("No bindings metadata produced; rebuild skate3_xenos_translate with metadata support")
    (out / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
    lines = ["# Skate 3 compiled shader math", "", "PRIVATE game-derived output. Do not commit or redistribute.", "",
             "Native disassembly -> existing ReXGlue/Xenia SPIR-V translation -> SPIRV-Cross GLSL.",
             "Names are annotations only; equations and instruction listings are preserved.", "",
             "Physics return checkpoint: research/PHYSICS_RETURN.md in the C++ project.", "",
             "| Program | Stage | Vertex input caveat |", "| --- | --- | --- |"]
    for p in manifest["programs"]:
        lines.append(f"| [{p['program']}]({p['program']}.md) | {p['stage']} | {'UNPATCHED FETCHES' if p['vertex_fetch_placeholders'] else ''} |")
    if manifest["errors"]:
        lines += ["", "## Errors", ""] + [f"- {e}" for e in manifest["errors"]]
    (out / "INDEX.md").write_text("\n".join(lines) + "\n", encoding="utf-8")
    print(f"Validated/readable: {len(manifest['programs'])}; errors: {len(manifest['errors'])}\n{out / 'INDEX.md'}", flush=True)
    return 1 if manifest["errors"] or not manifest["programs"] else 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (ValueError, OSError) as error:
        print(f"ERROR: {error}", file=sys.stderr)
        sys.exit(2)
