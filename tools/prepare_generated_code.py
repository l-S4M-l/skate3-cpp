#!/usr/bin/env python3
"""Regenerate src/generated/*.inc (transcribed TU3 game code) from the user's own TU3 image.

Usage: python -B tools/prepare_generated_code.py [--image BIN] [--stage DIR] [--out DIR]
                                                 [--listing-tool EXE] [--compare DIR]
  --image         mapped TU3 image (default: private/menu/tu3-mapped.bin, made by tools/prepare_tu3.py)
  --stage         staged game folder with default.xex + default.xexp (default: private/tu3/game)
  --out           where the .inc files go (default: src/generated, which is git-ignored)
  --listing-tool  skate3_ppc_listing (default: SKATE3_PPC_LISTING, else any build folder);
                  build it from tools/ppc_listing/CMakeLists.txt
  --compare       after generating, compare each .inc byte for byte with this folder
  --work          folder for the image copy, listings and staging (default: research/private/tu3;
                  the CMake build passes its own build folder, research/DEV_SETUP.md)

Steps (all outputs stay private / ignored):
  1. research/private/tu3/tu3-mapped.bin and tu3-image.json (sections from the image's PE header,
     identities of the base XEX, the TU patch and the image).
  2. For every config in tools/listing_transcriber/*.json: each listing it names
     (evidence/<ADDRESS>-*.asm, plus inline-call listings) is disassembled over the function's
     full extent from the image's .pdata table.
  3. tools/listing_transcriber/transcribe.py <config> <out>/<config stem>.inc
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
import re
import shutil
import struct
import subprocess
import sys
from pathlib import Path

TOOLS = Path(__file__).resolve().parent
ROOT = TOOLS.parent
CONFIGS = TOOLS / "listing_transcriber"
RESEARCH = ROOT / "research/private/tu3"


def sha256(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def find_tool(explicit: Path | None) -> Path:
    if explicit:
        return explicit
    env = os.environ.get("SKATE3_PPC_LISTING")
    if env:
        return Path(env)
    found = [p for pattern in ("build*/**/skate3_ppc_listing.exe", "work/*/**/skate3_ppc_listing.exe")
             for p in ROOT.glob(pattern) if p.is_file()]
    if not found:
        raise SystemExit("skate3_ppc_listing not built (see tools/ppc_listing/CMakeLists.txt)")
    return max(found, key=lambda p: p.stat().st_mtime)


def execution_info(xex: bytes):
    """XEX2 optional header 0x40006 (execution info): media, version, base version, title."""
    for i in range(struct.unpack_from(">I", xex, 20)[0]):
        key, value = struct.unpack_from(">II", xex, 24 + i * 8)
        if key == 0x40006:
            media, version, base_version, title = struct.unpack_from(">4I", xex, value)
            return {"media_id": f"{media:08x}", "version": f"{version:08x}",
                    "base_version": f"{base_version:08x}", "title_id": f"{title:08x}"}
    return None


def image_meta(image: bytes, stage: Path) -> dict:
    pe = struct.unpack_from("<I", image, 0x3C)[0]
    machine, count, _, _, _, opt_size, _ = struct.unpack_from("<HHIIIHH", image, pe + 4)
    opt = pe + 24
    base = struct.unpack_from("<I", image, opt + 28)[0]
    entry = base + struct.unpack_from("<I", image, opt + 16)[0]
    sections = []
    for i in range(count):
        at = opt + opt_size + 40 * i
        name = image[at:at + 8].split(b"\0")[0].decode("ascii")
        size, rva = struct.unpack_from("<II", image, at + 8)
        flags = struct.unpack_from("<I", image, at + 36)[0]
        sections.append({"name": name, "address": base + rva, "size": size, "flags": flags})
    meta = {"base": base, "entry": entry, "machine": machine, "sha256": sha256(image), "sections": sections}
    xex, xexp = stage / "default.xex", stage / "default.xexp"
    if xex.is_file():
        data = xex.read_bytes()
        meta["source_sha256"] = sha256(data)
        meta["source_execution_info"] = execution_info(data)
    if xexp.is_file():
        meta["patch_sha256"] = sha256(xexp.read_bytes())
    return meta


def function_extents(image: bytes, meta: dict) -> dict[int, int]:
    """Xbox 360 .pdata: (BeginAddress, flags) big-endian; FunctionLength (instructions) is
    bits 8..29 of the flags word, PrologLength bits 0..7."""
    pdata = next(s for s in meta["sections"] if s["name"] == ".pdata")
    start = pdata["address"] - meta["base"]
    extents = {}
    for at in range(start, start + pdata["size"] - 7, 8):
        begin, flags = struct.unpack_from(">II", image, at)
        if begin == 0:
            continue
        extents[begin] = begin + ((flags >> 8) & 0x3FFFFF) * 4
    return extents


def call_targets(image: bytes, meta: dict) -> set[int]:
    """Direct `bl` targets in .text (opcode 18, AA=0, LK=1): leaf helpers without .pdata entries
    are still reached this way, so they mark function starts too."""
    text = next(s for s in meta["sections"] if s["name"] == ".text")
    start = text["address"] - meta["base"]
    targets = set()
    for i, (word,) in enumerate(struct.iter_unpack(">I", image[start:start + (text["size"] & ~3)])):
        if word >> 26 == 18 and word & 3 == 1:
            li = word & 0x03FFFFFC
            if li & 0x02000000:
                li -= 0x04000000
            targets.add(text["address"] + i * 4 + li)
    return targets


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--image", type=Path, default=ROOT / "private/menu/tu3-mapped.bin")
    ap.add_argument("--stage", type=Path, default=ROOT / "private/tu3/game")
    ap.add_argument("--out", type=Path, default=ROOT / "src/generated")
    ap.add_argument("--listing-tool", type=Path)
    ap.add_argument("--compare", type=Path)
    ap.add_argument("--work", type=Path, default=RESEARCH)
    args = ap.parse_args()
    work = args.work.resolve()

    image = args.image.read_bytes()
    tool = find_tool(args.listing_tool)
    work.mkdir(parents=True, exist_ok=True)
    (work / "evidence").mkdir(exist_ok=True)
    if args.image.resolve() != (work / "tu3-mapped.bin").resolve():
        shutil.copyfile(args.image, work / "tu3-mapped.bin")
    meta = image_meta(image, args.stage.resolve())
    (work / "tu3-image.json").write_text(json.dumps(meta, indent=2), encoding="utf-8")
    extents = function_extents(image, meta)
    starts = set(extents) | call_targets(image, meta)
    print(f"PREPARE_CODE image {meta['sha256'][:12]}..., {len(meta['sections'])} sections, {len(extents)} functions")

    configs = sorted(CONFIGS.glob("*.json"))
    listings = set()
    for cfg_path in configs:
        cfg = json.loads(cfg_path.read_text(encoding="utf-8"))
        listings.add(cfg["listing"])
        listings.update(cfg.get("inline_calls", {}).values())
    for rel in sorted(listings):
        address = int(re.match(r"evidence/([0-9A-Fa-f]{8})", rel).group(1), 16)
        if address in extents:
            end, how = extents[address], "pdata"
        else:
            # Leaf helpers have no .pdata (unwind) entry: end at the next function start
            # (a .pdata entry or a direct call target).
            later = [begin for begin in starts if begin > address]
            if not later:
                raise SystemExit(f"{rel}: no function after {address:08X}")
            end, how = min(later), "next-start"
        out = subprocess.run([str(tool), str(work / "tu3-mapped.bin"), f"{meta['base']:08X}",
                              f"{address:08X}", f"{end:08X}"], capture_output=True, text=True)
        if out.returncode != 0:
            raise SystemExit(f"{rel}: listing failed ({out.stderr.strip()})")
        (work / rel).write_text(out.stdout, encoding="ascii")
        print(f"PREPARE_CODE listing {rel}: {(end - address) // 4} instructions ({how})")

    # Transcribe into a fresh staging folder (transcribe.py never overwrites), then copy into
    # --out only if every config succeeded, so a failed run leaves the existing code intact.
    staging = work / "generated-staging"
    if staging.exists():
        shutil.rmtree(staging)
    staging.mkdir()
    results = []
    for cfg_path in configs:
        target = staging / (cfg_path.stem + ".inc")
        run = subprocess.run([sys.executable, "-B", str(CONFIGS / "transcribe.py"), str(cfg_path), str(target),
                              "--root", str(work)],
                             capture_output=True, text=True)
        entry = {"config": cfg_path.name, "exit": run.returncode, "output": str(target)}
        if run.returncode != 0:
            entry["error"] = (run.stdout + run.stderr).strip().splitlines()[-2:]
        elif args.compare:
            reference = args.compare / target.name
            entry["identical"] = reference.is_file() and reference.read_bytes() == target.read_bytes()
        results.append(entry)
        print(f"PREPARE_CODE {cfg_path.stem}: exit {run.returncode}"
              + (f", identical={entry['identical']}" if "identical" in entry else "")
              + (f" {entry['error']}" if "error" in entry else ""))
    failed = [r for r in results if r["exit"] != 0]
    if not failed:
        args.out.mkdir(parents=True, exist_ok=True)
        for r in results:
            shutil.copyfile(r["output"], args.out / Path(r["output"]).name)
            r["output"] = str(args.out / Path(r["output"]).name)
        shutil.rmtree(staging)
    (work / "prepare-generated-code.json").write_text(json.dumps(results, indent=1), encoding="utf-8")
    mismatched = [r for r in results if r.get("identical") is False]
    print(f"PREPARE_CODE {'installed into ' + str(args.out) if not failed else 'FAILED; ' + str(args.out) + ' left unchanged'}"
          + (f"; {len(mismatched)} differ from {args.compare}" if args.compare else ""))
    return 1 if failed or mismatched else 0


if __name__ == "__main__":
    raise SystemExit(main())
