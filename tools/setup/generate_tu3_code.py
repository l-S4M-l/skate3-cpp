#!/usr/bin/env python3
"""Build step: the TU3 image and the 9 physics transcriptions (*.inc) from your own default.xex + TU3.

  python -B tools/setup/generate_tu3_code.py XEX XEXP XEX_DUMP PPC_LISTING OUT_DIR

XEX, XEXP    skate 3 files/prepared/game/default.xex and prepared/tu3/default.xexp
XEX_DUMP     skate3_xex_dump (tools/xex_dump.cpp over the in-repo XEX2 reader, xex/)
PPC_LISTING  skate3_ppc_listing (tools/ppc_listing, ReXGlue disassembler source from .deps)
OUT_DIR      a build folder's generated/tu3 (git-ignored): tu3-mapped.bin, evidence/*.asm and the .inc files

1. Stages default.xex + default.xexp side by side and dumps the patched TU3 image with skate3_xex_dump.
2. Checks the image against tools/setup/known_files.json (the whole image, and the code/data body from 0x82001000 on,
   which older ReXGlue dumps also match). A different image stops the build: the transcriptions are TU3 addresses.
3. Runs tools/prepare_generated_code.py with this folder as its work folder (listings + transcription).
CMake runs this when an input or one of the scripts changes (CMakeLists.txt). research/DEV_SETUP.md.
"""
from __future__ import annotations

import hashlib
import json
import shutil
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
TOOLS = HERE.parent


def main() -> int:
    if len(sys.argv) != 6:
        raise SystemExit(__doc__)
    xex, xexp, dumper, listing, out = (Path(a).resolve() for a in sys.argv[1:])
    known = json.loads((HERE / "known_files.json").read_text(encoding="utf-8"))["tu3_image"]
    stage = out / "stage"
    stage.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(xex, stage / "default.xex")
    shutil.copyfile(xexp, stage / "default.xexp")
    image = out / "tu3-mapped.bin"
    fresh = out / "tu3-mapped.bin.new"
    proc = subprocess.run([str(dumper), str(stage), str(fresh)], capture_output=True, text=True)
    if proc.returncode != 0 or not fresh.is_file():
        sys.stderr.write((proc.stdout + proc.stderr)[-4000:])
        raise SystemExit(f"generate_tu3_code: skate3_xex_dump failed (exit {proc.returncode})")
    data = fresh.read_bytes()
    body = hashlib.sha256(data[known["body_from"]:]).hexdigest()
    full = hashlib.sha256(data).hexdigest()
    if body != known["body_sha256"] or full != known["sha256"]:
        raise SystemExit(f"generate_tu3_code: the TU3 image from these files is not the recorded TU3 image (SHA-256 {full}, "
                         f"body {body}); the physics transcriptions are made for that image. See research/DEV_SETUP.md.")
    fresh.replace(image)
    print(f"TU3_IMAGE matches ({full[:12]}..., body {body[:12]}...)", flush=True)
    proc = subprocess.run([sys.executable, "-B", str(TOOLS / "prepare_generated_code.py"), "--image", str(image),
                           "--stage", str(stage), "--out", str(out), "--listing-tool", str(listing), "--work", str(out)])
    return proc.returncode


if __name__ == "__main__":
    raise SystemExit(main())
