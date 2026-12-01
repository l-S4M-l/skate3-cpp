#!/usr/bin/env python3
"""ctest setup_readers: the SETUP readers on small synthetic images (no game data needed).

- XDVDFS: a game-only disc image with a nested folder; and the same image behind a full-disc (XGD3) offset.
- STFS: a LIVE package with a contiguous file and a file whose blocks are chained backwards through the hash table.
- Zip extraction refuses paths that leave the destination.
"""
from __future__ import annotations

import io
import struct
import sys
import tempfile
import zipfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import setup as setup_module  # noqa: E402
from stfs import StfsPackage  # noqa: E402
from xdvdfs import SECTOR, XdvdfsImage  # noqa: E402

FAILS = []


def check(cond: bool, what: str) -> None:
    print(("PASS " if cond else "FAIL ") + what)
    if not cond:
        FAILS.append(what)


def dir_entry(left: int, right: int, sector: int, size: int, attrs: int, name: str) -> bytes:
    e = struct.pack("<HHIIBB", left, right, sector, size, attrs, len(name)) + name.encode()
    return e + b"\xff" * (-len(e) % 4)


def make_xiso(offset: int = 0) -> bytes:
    xex, db = b"XEX2" + bytes(range(200)), bytes((i * 7) & 255 for i in range(5000))
    img = bytearray(offset + 40 * SECTOR)

    def put(sector: int, data: bytes):
        at = offset + sector * SECTOR
        img[at:at + len(data)] = data
    # root (sector 33): "data" (dir) with right child "default.xex"
    e0 = dir_entry(0, 0, 34, SECTOR, 0x10, "data")
    e1 = dir_entry(0, 0, 37, len(xex), 0x20, "default.xex")
    root = bytearray(dir_entry(0, len(e0) // 4, 34, SECTOR, 0x10, "data")) + e1
    put(33, bytes(root) + b"\xff" * (SECTOR - len(root)))
    big = dir_entry(0, 0, 35, SECTOR, 0x10, "big")
    put(34, big + b"\xff" * (SECTOR - len(big)))
    dbe = dir_entry(0, 0, 38, len(db), 0x20, "db.big")
    put(35, dbe + b"\xff" * (SECTOR - len(dbe)))
    put(37, xex)
    put(38, db)
    vd = b"MICROSOFT*XBOX*MEDIA" + struct.pack("<II", 33, SECTOR) + bytes(8)
    vd = vd + bytes(0x7EC - len(vd)) + b"MICROSOFT*XBOX*MEDIA"
    put(32, vd)
    return bytes(img)


def test_xiso(tmp: Path) -> None:
    for offset in (0, 0x02080000):  # game-only image, and behind an XGD3 full-disc offset (smaller than XGD2's)
        iso = tmp / f"t{offset}.iso"
        iso.write_bytes(make_xiso(offset))
        with XdvdfsImage(iso) as img:
            files = {f.path: f for f in img.files()}
            check(set(files) == {"data/big/db.big", "default.xex"}, f"xdvdfs lists the tree (offset {offset:#x})")
            dest = tmp / f"out{offset}" / "data/big/db.big"
            img.copy_to(files["data/big/db.big"], dest)
            check(dest.read_bytes() == bytes((i * 7) & 255 for i in range(5000)), f"xdvdfs copies a file unchanged (offset {offset:#x})")
            check(img.read(files["default.xex"])[:4] == b"XEX2", f"xdvdfs reads default.xex (offset {offset:#x})")


def make_stfs() -> tuple[bytes, bytes, bytes]:
    first_table = 0xB000
    a = bytes((i * 3) & 255 for i in range(6000))          # blocks 1..2, contiguous
    b = bytes((i * 11 + 5) & 255 for i in range(5000))     # blocks 4 -> 3, chained
    data = bytearray(first_table + 8 * 0x1000)
    data[0:4] = b"LIVE"
    struct.pack_into(">I", data, 0x340, 0xAD0E)            # header size -> first table at 0xB000
    struct.pack_into(">I", data, 0x344, 0x00000002)        # content type: DLC
    struct.pack_into(">I", data, 0x360, 0x454108E6)        # title
    name = "Test Pack".encode("utf-16-be")
    data[0x411:0x411 + len(name)] = name
    data[0x379] = 0x24                                     # STFS volume descriptor
    data[0x37B] = 0x01                                     # block separation: one hash-table block
    struct.pack_into("<H", data, 0x37C, 1)                 # file table: 1 block
    data[0x37E:0x381] = (0).to_bytes(3, "little")          # at block 0
    struct.pack_into(">I", data, 0x395, 5)                 # allocated blocks

    def block(n: int) -> int:                              # data block n (below 0xAA): after the level-0 table
        return first_table + (1 + n) * 0x1000

    def entry(i: int, name: str, contiguous: bool, blocks: int, first: int, size: int):
        at = block(0) + i * 0x40
        data[at:at + len(name)] = name.encode()
        data[at + 0x28] = len(name) | (0x40 if contiguous else 0)
        data[at + 0x29:at + 0x2C] = blocks.to_bytes(3, "little")
        data[at + 0x2C:at + 0x2F] = blocks.to_bytes(3, "little")
        data[at + 0x2F:at + 0x32] = first.to_bytes(3, "little")
        struct.pack_into(">h", data, at + 0x32, -1)
        struct.pack_into(">I", data, at + 0x34, size)
    entry(0, "a.big", True, 2, 1, len(a))
    entry(1, "b.big", False, 2, 4, len(b))
    data[block(1):block(1) + 0x1000] = a[:0x1000]
    data[block(2):block(2) + len(a) - 0x1000] = a[0x1000:]
    data[block(4):block(4) + 0x1000] = b[:0x1000]
    data[block(3):block(3) + len(b) - 0x1000] = b[0x1000:]
    # level-0 hash table: entry n = {sha1[20], status, next block (u24 BE)}; block 4 -> 3
    struct.pack_into(">I", data, first_table + 4 * 0x18 + 0x14, 0x80000003)
    return bytes(data), a, b


def test_stfs(tmp: Path) -> None:
    raw, a, b = make_stfs()
    pkg_path = tmp / "pack"
    pkg_path.write_bytes(raw)
    check(setup_module.looks_like(pkg_path), "stfs: looks_like")
    with StfsPackage(pkg_path) as pkg:
        check(pkg.title_id == 0x454108E6 and pkg.content_type == 2 and pkg.display_name == "Test Pack", "stfs: header fields")
        files = {f.name: f for f in pkg.files()}
        check(set(files) == {"a.big", "b.big"}, "stfs: file table")
        check(pkg.read(files["a.big"]) == a, "stfs: contiguous file")
        check(pkg.read(files["b.big"]) == b, "stfs: file chained through the hash table")
        dest = tmp / "dlc" / "b.big"
        pkg.copy_to(files["b.big"], dest)
        check(dest.read_bytes() == b, "stfs: copy_to")


def test_zip_guard(tmp: Path) -> None:
    buf = io.BytesIO()
    with zipfile.ZipFile(buf, "w") as z:
        z.writestr("ok/inside.txt", "fine")
        z.writestr("../escape.txt", "bad")
    try:
        with zipfile.ZipFile(io.BytesIO(buf.getvalue())) as z:
            setup_module.safe_extract(z, tmp / "unzip", None)
        check(False, "zip: refuses a path outside the destination")
    except setup_module.SetupError:
        check(not (tmp / "escape.txt").exists(), "zip: refuses a path outside the destination")


def main() -> int:
    with tempfile.TemporaryDirectory() as t:
        tmp = Path(t)
        test_xiso(tmp)
        test_stfs(tmp)
        test_zip_guard(tmp)
    print(f"{len(FAILS)} failure(s)")
    return 1 if FAILS else 0


if __name__ == "__main__":
    raise SystemExit(main())
