#!/usr/bin/env python3
"""Prepare the TU3 inputs from the user's own Skate 3 files.

Usage: python -B tools/prepare_tu3.py TITLE_UPDATE GAME [--private DIR] [--allow-unverified]
  TITLE_UPDATE  the Xbox LIVE title-update package (e.g. TU_12K2276_000000C000000.00000000000O3)
  GAME          default.xex or the extracted game folder that contains it
  --private     output root, must be a private/ folder (default: <repo>/private)

Steps:
  1. Check the base default.xex and the TU package against the identities recorded in
     research/PARITY_STATUS.md (a mismatch stops unless --allow-unverified).
  2. Read the package's STFS file table (independent reader, format per public Free60
     documentation) and extract default.xexp; check its SHA-256.
  3. Stage <private>/tu3/game/{default.xex, default.xexp} for the image dumper. The user's
     game folder is never modified.
  4. If skate3_xex_dump is available (SKATE3_XEX_DUMP, or any build folder: every build makes it, xex/), dump the
     patched image to <private>/menu/tu3-mapped.bin and check its SHA-256. Otherwise verify an existing
     tu3-mapped.bin against the recorded hash and report that the dumper is not built.
     RESEARCH ONLY: the game maps default.xex + TU3 itself (tools/deck_viewer/retail_tu3.cpp, research/XEX_READER.md)
     and never reads this image.
  5. Write <private>/tu3/prepare-tu3.json.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
import shutil
import struct
import subprocess
import sys
from pathlib import Path

TOOLS = Path(__file__).resolve().parent
ROOT = TOOLS.parent

# RECOVERED identities (research/PARITY_STATUS.md "Reference identity").
BASE_XEX_SHA = "c4872d721a21bbb50b78551f75cd44b0fd3dbccd9611a337d18da449fc2e3ada"
TU_PACKAGE_SHA = "a3fcff1e0b6059d307e9877063e50a99aca8ac41c93ca054de653f7bf16bca0e"
XEXP_SHA = "eb9ef9109dfa6d940df2e156e7eaeda4603d2b2319ca6451f324b1c27f2b1f4c"
# The raw image (the in-repo reader and ReXGlue 0.10.0). Older ReXGlue dumps wrote loader values into the kernel
# variable-import slots of the header page (740f1780...): the body hash still matches those.
MAPPED_IMAGE_SHA = "f4aa113eb541bfba03dbc108cf5ab43f58c965b20fa3b82f9c40938a0ad841c4"
# SHA-256 of the image from 0x82001000 on. The first page holds loader-written header
# fields that differ between ReXGlue builds (SDK 0.10.0 vs the earlier fork build differ
# in 34 bytes at 0x820005E4..0x820007EF only); code and data are identical.
MAPPED_BODY_SHA = "2a7153ddae54d06b9b79fca45364c2607e48a1a6b240562fdbdbeec6d544eb84"
HEADER_PAGE = 0x1000

BLOCK = 0x1000
PER_TABLE = 0xAA        # data blocks covered by one level-0 hash table
PER_LEVEL1 = 0x70E4     # data blocks covered by one level-1 hash table


def sha256(data: bytes | Path) -> str:
    if isinstance(data, Path):
        h = hashlib.sha256()
        with data.open("rb") as f:
            for chunk in iter(lambda: f.read(1 << 20), b""):
                h.update(chunk)
        return h.hexdigest()
    return hashlib.sha256(data).hexdigest()


class Stfs:
    """Minimal read-only STFS (LIVE/PIRS/CON) reader: file table plus contiguous files."""

    def __init__(self, data: bytes):
        if data[:4] not in (b"LIVE", b"PIRS", b"CON "):
            raise SystemExit("Not an Xbox STFS package (expected LIVE/PIRS/CON magic)")
        self.data = data
        header_size = struct.unpack_from(">I", data, 0x340)[0]
        self.first_block = (header_size + 0xFFF) & ~0xFFF
        vd = 0x379
        if data[vd] != 0x24:
            raise SystemExit("Unsupported STFS volume descriptor")
        self.separation = data[vd + 2]
        self.table_blocks = struct.unpack_from("<H", data, vd + 3)[0]
        self.table_start = data[vd + 5] | data[vd + 6] << 8 | data[vd + 7] << 16
        self.total_blocks = struct.unpack_from(">I", data, vd + 0x1C)[0]
        # Read-only (LIVE/PIRS) packages keep one copy of each hash table; CON keeps two.
        self.shift = 0 if (self.separation & 1) else 1

    def offset(self, block: int) -> int:
        base = ((block + PER_TABLE) // PER_TABLE) << self.shift
        physical = block + base
        if block >= PER_TABLE:
            physical += ((block + PER_LEVEL1) // PER_LEVEL1) << self.shift
            if block >= PER_LEVEL1:
                physical += 1 << self.shift
        return self.first_block + physical * BLOCK

    def files(self):
        entries, raw = [], b"".join(
            self.data[self.offset(self.table_start + i):self.offset(self.table_start + i) + BLOCK]
            for i in range(self.table_blocks))
        for at in range(0, len(raw), 0x40):
            name_len = raw[at + 0x28] & 0x3F
            if name_len == 0:
                break
            flags = raw[at + 0x28]
            name = raw[at:at + name_len].decode("ascii", "replace")
            start = raw[at + 0x2F] | raw[at + 0x30] << 8 | raw[at + 0x31] << 16
            blocks = raw[at + 0x29] | raw[at + 0x2A] << 8 | raw[at + 0x2B] << 16
            parent = struct.unpack_from(">h", raw, at + 0x32)[0]
            size = struct.unpack_from(">I", raw, at + 0x34)[0]
            entries.append({"name": name, "directory": bool(flags & 0x80), "contiguous": bool(flags & 0x40),
                            "start": start, "blocks": blocks, "parent": parent, "size": size})
        for e in entries:
            parts, p = [e["name"]], e["parent"]
            while p not in (-1, 0xFFFF) and 0 <= p < len(entries):
                parts.insert(0, entries[p]["name"])
                p = entries[p]["parent"]
            e["path"] = "/".join(parts)
        return entries

    def read(self, entry) -> bytes:
        if not entry["contiguous"] and entry["blocks"] > 1:
            raise SystemExit(f"{entry['path']}: non-contiguous STFS file (hash-chain walk not implemented)")
        out = bytearray()
        for i in range(entry["blocks"]):
            at = self.offset(entry["start"] + i)
            out += self.data[at:at + BLOCK]
        return bytes(out[:entry["size"]])


def find_dumper() -> Path | None:
    explicit = os.environ.get("SKATE3_XEX_DUMP")
    if explicit:
        return Path(explicit) if Path(explicit).is_file() else None
    found = [p for pattern in ("build*/**/skate3_xex_dump.exe", "work/*/**/skate3_xex_dump.exe")
             for p in ROOT.glob(pattern) if p.is_file()]
    return max(found, key=lambda p: p.stat().st_mtime) if found else None


def check_image(path: Path, allow: bool, report: dict) -> None:
    data = path.read_bytes()
    full, body = sha256(data), sha256(data[HEADER_PAGE:])
    report["tu3_mapped_image"] = {"sha256": full, "full_match": full == MAPPED_IMAGE_SHA,
                                  "body_sha256": body, "body_match": body == MAPPED_BODY_SHA}
    if full == MAPPED_IMAGE_SHA:
        print("PREPARE_TU3 tu3_mapped_image: matches the recorded identity")
    elif body == MAPPED_BODY_SHA:
        print("PREPARE_TU3 tu3_mapped_image: code/data match the recorded identity (loader header page differs)")
    else:
        print("PREPARE_TU3 tu3_mapped_image: DIFFERS from the recorded identity")
        if not allow:
            raise SystemExit("tu3-mapped.bin is not the recorded TU3 image; rerun with --allow-unverified to continue anyway")


def check(label: str, actual: str, expected: str, allow: bool, report: dict) -> None:
    ok = actual == expected
    report[label] = {"sha256": actual, "expected": expected, "match": ok}
    print(f"PREPARE_TU3 {label}: {'matches' if ok else 'DIFFERS from'} the recorded identity")
    if not ok and not allow:
        raise SystemExit(f"{label} is not the recorded TU3 identity; rerun with --allow-unverified to continue anyway")


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("title_update", type=Path)
    ap.add_argument("game", type=Path)
    ap.add_argument("--private", type=Path, default=ROOT / "private")
    ap.add_argument("--allow-unverified", action="store_true")
    args = ap.parse_args()

    private = args.private.resolve()
    if "private" not in {p.lower() for p in private.parts}:
        raise SystemExit("TU3 outputs must stay under a private/ folder")
    base = args.game.resolve()
    if base.is_dir():
        base = base / "default.xex"
    if not base.is_file() or base.name.lower() != "default.xex":
        raise SystemExit("Select default.xex or the extracted game folder that contains it")
    package = args.title_update.resolve()
    if not package.is_file():
        raise SystemExit(f"Title update package not found: {package}")

    report: dict = {"base_xex": str(base), "title_update": str(package)}
    check("base_xex", sha256(base), BASE_XEX_SHA, args.allow_unverified, report)
    check("title_update_package", sha256(package), TU_PACKAGE_SHA, args.allow_unverified, report)
    # The base header reports media ID 1488D4E4 while the public TU3 reference names
    # 5C087C2C (research/PARITY_STATUS.md): the base-XEX/TU3 identity warning stays open.
    report["identity_warning"] = "base media ID 1488D4E4 vs public TU3 reference 5C087C2C; unresolved"

    stfs = Stfs(package.read_bytes())
    entries = stfs.files()
    report["package_files"] = [e["path"] for e in entries if not e["directory"]]
    xexp_entry = next((e for e in entries if e["path"].lower() == "default.xexp"), None)
    if xexp_entry is None:
        raise SystemExit("The title update has no default.xexp")
    xexp = stfs.read(xexp_entry)
    check("default_xexp", sha256(xexp), XEXP_SHA, args.allow_unverified, report)

    stage = private / "tu3" / "game"
    stage.mkdir(parents=True, exist_ok=True)
    shutil.copy2(base, stage / "default.xex")
    (stage / "default.xexp").write_bytes(xexp)
    report["staged_game"] = str(stage)

    image = private / "menu" / "tu3-mapped.bin"
    dumper = find_dumper()
    report["dumper"] = str(dumper) if dumper else None
    if dumper:
        image.parent.mkdir(parents=True, exist_ok=True)
        fresh = image.with_suffix(".bin.new")
        proc = subprocess.run([str(dumper), str(stage), str(fresh)], capture_output=True, text=True)
        report["dump_output"] = (proc.stdout + proc.stderr).strip().splitlines()[-3:]
        if proc.returncode != 0 or not fresh.is_file():
            raise SystemExit(f"skate3_xex_dump failed (exit {proc.returncode})")
        check_image(fresh, args.allow_unverified, report)
        if image.is_file() and image.read_bytes() != fresh.read_bytes():
            image.replace(image.with_suffix(".bin.previous"))  # keep the earlier dump
        fresh.replace(image)
        report["image"] = "dumped"
    elif image.is_file():
        check_image(image, True, report)
        report["image"] = "existing (dumper not built: build any preset, target skate3_xex_dump)"
    else:
        report["image"] = "missing (dumper not built: build any preset, target skate3_xex_dump)"
    print(f"PREPARE_TU3 image: {report['image']}")

    (private / "tu3").mkdir(parents=True, exist_ok=True)
    (private / "tu3" / "prepare-tu3.json").write_text(json.dumps(report, indent=1), encoding="utf-8")
    return 1 if report["image"].startswith("missing") else 0


if __name__ == "__main__":
    raise SystemExit(main())
