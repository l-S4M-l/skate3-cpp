"""Read-only Xbox 360 STFS package reader (LIVE / PIRS / CON): title updates and DLC packages.

Block arithmetic as in assets/src/stfs_package.cpp (the game's own C++ reader) and the public
STFS descriptions. The package is memory-mapped, so a 500 MB DLC pack is never read whole.
Files are walked through the hash-table chain, so non-contiguous files work too.
"""
from __future__ import annotations

import mmap
import struct
from dataclasses import dataclass
from pathlib import Path

BLOCK = 0x1000
PER_TABLE = 0xAA        # data blocks covered by one level-0 hash table
PER_LEVEL1 = 0x70E4     # data blocks covered by one level-1 hash table
MAGICS = (b"LIVE", b"PIRS", b"CON ")


class StfsError(Exception):
    pass


@dataclass(frozen=True)
class StfsFile:
    path: str
    name: str
    folder: bool
    contiguous: bool
    first_block: int
    blocks: int
    size: int


def looks_like(path: Path) -> bool:
    try:
        with Path(path).open("rb") as f:
            head = f.read(0x380)
    except OSError:
        return False
    return len(head) >= 0x380 and head[:4] in MAGICS and head[0x379] == 0x24


class StfsPackage:
    def __init__(self, path: Path):
        self.path = Path(path)
        self._file = self.path.open("rb")
        try:
            self._map = mmap.mmap(self._file.fileno(), 0, access=mmap.ACCESS_READ)
        except ValueError as e:
            self._file.close()
            raise StfsError(f"{self.path}: empty file") from e
        b = self._map
        if len(b) < 0x1000 or b[:4] not in MAGICS:
            self.close()
            raise StfsError(f"{self.path}: not an Xbox 360 package (no CON / LIVE / PIRS magic)")
        if b[0x379] != 0x24:
            self.close()
            raise StfsError(f"{self.path}: not an STFS volume")
        self.magic = bytes(b[:4]).decode("ascii").strip()
        header_size = struct.unpack_from(">I", b, 0x340)[0]
        self.content_type = struct.unpack_from(">I", b, 0x344)[0]
        self.title_id = struct.unpack_from(">I", b, 0x360)[0]
        self.display_name = bytes(b[0x411:0x411 + 0x80]).decode("utf-16-be", "replace").split("\0", 1)[0]
        self.first_table = (header_size + 0xFFF) & ~0xFFF
        self.separation = b[0x37B]
        self.shift = (~self.separation) & 1  # hash tables take two blocks when bit 0 is clear
        # The CON package 8B9253EB... (DLC "Time is Money") sets the separation bit (one table block) but stores
        # two copies of each hash table: the first table's block-0 hash repeats one block later. Detect the second
        # copy from the data and use two-block tables then (as tools/dlc/catalog_dlc.py does; RECOVERED from that
        # one file).
        a0, a1 = self.first_table, self.first_table + BLOCK
        if self.shift == 0 and a1 + 20 <= len(b) and any(b[a0:a0 + 20]) and b[a0:a0 + 20] == b[a1:a1 + 20]:
            self.shift = 1
        self.table_blocks = b[0x37C] | b[0x37D] << 8
        self.table_start = b[0x37E] | b[0x37F] << 8 | b[0x380] << 16
        self.allocated = struct.unpack_from(">I", b, 0x395)[0]
        self._files = self._read_table()

    def close(self) -> None:
        if getattr(self, "_map", None) is not None:
            self._map.close()
            self._map = None
        self._file.close()

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.close()

    def block_offset(self, block: int) -> int:
        backing = (((block + PER_TABLE) // PER_TABLE) << self.shift) + block
        if block >= PER_TABLE:
            backing += ((block + PER_LEVEL1) // PER_LEVEL1) << self.shift
            if block >= PER_LEVEL1:
                backing += 1 << self.shift
        return self.first_table + (backing << 12)

    def next_block(self, block: int) -> int:
        b = self._map
        step = 0xAC if self.shift else 0xAB
        table = 0
        if block >= PER_TABLE:
            table = (block // PER_TABLE) * step + ((block // PER_LEVEL1 + 1) << self.shift)
            if block >= PER_LEVEL1:
                table += 1 << self.shift
        at = self.first_table + (table << 12) + (block % PER_TABLE) * 0x18
        # Which copy of the table is current: the descriptor's bit 1 at the top level,
        # the level-1 entry's status bit 0x40 below it.
        if self.allocated <= PER_TABLE:
            at += (b[0x37B] & 2) << 0xB
        else:
            level1 = self.first_table + (step << 12) + ((b[0x37B] & 2) << 0xB)
            status_at = level1 + (block // PER_TABLE) * 0x18 + 0x14
            if status_at >= len(b):
                raise StfsError(f"{self.path}: hash table outside the package")
            at += (b[status_at] & 0x40) << 6
        if at + 0x18 > len(b):
            raise StfsError(f"{self.path}: hash table outside the package")
        return b[at + 0x15] << 16 | b[at + 0x16] << 8 | b[at + 0x17]

    def _read_table(self) -> list[StfsFile]:
        b = self._map
        raw = []
        block = self.table_start
        for t in range(self.table_blocks):
            at = self.block_offset(block)
            if at + BLOCK > len(b):
                raise StfsError(f"{self.path}: file table outside the package")
            for e in range(0x40):
                entry = at + e * 0x40
                flags = b[entry + 0x28]
                length = flags & 0x3F
                if not length:
                    continue
                raw.append({
                    "name": bytes(b[entry:entry + length]).decode("latin-1"),
                    "folder": bool(flags & 0x80), "contiguous": bool(flags & 0x40),
                    "blocks": b[entry + 0x29] | b[entry + 0x2A] << 8 | b[entry + 0x2B] << 16,
                    "first": b[entry + 0x2F] | b[entry + 0x30] << 8 | b[entry + 0x31] << 16,
                    "parent": struct.unpack_from(">h", b, entry + 0x32)[0],
                    "size": struct.unpack_from(">I", b, entry + 0x34)[0],
                })
            if t + 1 < self.table_blocks:
                block = self.next_block(block)
        files = []
        for e in raw:
            if "/" in e["name"] or "\\" in e["name"] or e["name"] in (".", ".."):
                raise StfsError(f"{self.path}: unsafe file name {e['name']!r}")
            parts, p, guard = [e["name"]], e["parent"], 0
            while p not in (-1, 0xFFFF) and 0 <= p < len(raw) and guard < 64:
                parts.insert(0, raw[p]["name"])
                p, guard = raw[p]["parent"], guard + 1
            files.append(StfsFile("/".join(parts), e["name"], e["folder"], e["contiguous"],
                                  e["first"], e["blocks"], e["size"]))
        return files

    def files(self) -> list[StfsFile]:
        return [f for f in self._files if not f.folder]

    def find(self, name: str) -> StfsFile | None:
        name = name.lower()
        return next((f for f in self.files() if f.path.lower() == name or f.name.lower() == name), None)

    def _chunks(self, f: StfsFile):
        b, block, done, n = self._map, f.first_block, 0, 0
        while done < f.size:
            if n > f.blocks + 1:
                raise StfsError(f"{f.path} runs past its block count")
            at = self.block_offset(block)
            take = min(BLOCK, f.size - done)
            if at + take > len(b):
                raise StfsError(f"{f.path}: block outside the package")
            yield b[at:at + take]
            done += take
            n += 1
            block = block + 1 if f.contiguous else self.next_block(block)

    def read(self, f: StfsFile) -> bytes:
        return b"".join(self._chunks(f))

    def copy_to(self, f: StfsFile, dest: Path, hasher=None) -> None:
        dest.parent.mkdir(parents=True, exist_ok=True)
        part = dest.with_name(dest.name + ".part")
        with part.open("wb") as out:
            for chunk in self._chunks(f):
                out.write(chunk)
                if hasher is not None:
                    hasher.update(chunk)
        part.replace(dest)
