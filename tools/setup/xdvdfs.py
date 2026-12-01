"""Read-only Xbox / Xbox 360 game-disc image (XDVDFS / XISO) reader.

Lists and extracts the files of a Skate 3 disc image unchanged. Format per the public
XDVDFS descriptions (the extract-xiso project): 2048-byte sectors; the volume descriptor
sits in sector 32 of the game partition and starts and ends with "MICROSOFT*XBOX*MEDIA";
directories are binary trees of entries
    u16 left, u16 right   (child entry offsets in 4-byte units, 0 = none, 0xFFFF = padding)
    u32 sector, u32 size  (little endian)
    u8 attributes         (0x10 = directory)
    u8 name length, name  (entries 4-byte aligned)
A full disc rip has a video partition in front of the game partition; a game-only ("xiso")
image starts at 0. Every known partition offset is tried.
"""
from __future__ import annotations

import mmap
import struct
from dataclasses import dataclass
from pathlib import Path

SECTOR = 2048
MAGIC = b"MICROSOFT*XBOX*MEDIA"
# Game-partition offsets: game-only image, XGD2 (most 360 discs, Skate 3), XGD3, original-Xbox XGD1.
PARTITION_OFFSETS = (0, 0x0FD90000, 0x02080000, 0x18300000)
ATTR_DIRECTORY = 0x10


class XdvdfsError(Exception):
    pass


@dataclass(frozen=True)
class DiscFile:
    path: str          # forward slashes, as on the disc
    sector: int
    size: int


class XdvdfsImage:
    def __init__(self, path: Path):
        self.path = Path(path)
        self._file = self.path.open("rb")
        try:
            self._map = mmap.mmap(self._file.fileno(), 0, access=mmap.ACCESS_READ)
        except ValueError as e:  # empty file
            self._file.close()
            raise XdvdfsError(f"{self.path}: empty file") from e
        self.partition = None
        for offset in PARTITION_OFFSETS:
            at = offset + 32 * SECTOR
            if at + SECTOR <= len(self._map) and self._map[at:at + 20] == MAGIC \
                    and self._map[at + 0x7EC:at + 0x7EC + 20] == MAGIC:
                self.partition = offset
                self.root_sector, self.root_size = struct.unpack_from("<II", self._map, at + 20)
                break
        if self.partition is None:
            self.close()
            raise XdvdfsError(f"{self.path}: not an Xbox 360 game disc image (no XDVDFS volume found)")

    def close(self) -> None:
        if getattr(self, "_map", None) is not None:
            self._map.close()
            self._map = None
        self._file.close()

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.close()

    def _offset(self, sector: int) -> int:
        return self.partition + sector * SECTOR

    def _directory(self, sector: int, size: int, prefix: str, out: list[DiscFile]) -> None:
        if size == 0:
            return
        base = self._offset(sector)
        if base + size > len(self._map):
            raise XdvdfsError(f"directory at sector {sector} runs past the end of the image")
        pending, seen = [0], set()
        while pending:
            rel = pending.pop()
            if rel in seen or rel + 14 > size:
                continue
            seen.add(rel)
            left, right, start, length, attrs, name_len = struct.unpack_from("<HHIIBB", self._map, base + rel)
            if left == 0xFFFF and right == 0xFFFF:
                continue  # sector padding
            name = bytes(self._map[base + rel + 14:base + rel + 14 + name_len]).decode("latin-1")
            if not name or "/" in name or "\\" in name or name in (".", ".."):
                raise XdvdfsError(f"unsafe or empty name in directory at sector {sector}")
            path = f"{prefix}{name}"
            if attrs & ATTR_DIRECTORY:
                self._directory(start, length, path + "/", out)
            else:
                out.append(DiscFile(path, start, length))
            if left:
                pending.append(left * 4)
            if right:
                pending.append(right * 4)

    def files(self) -> list[DiscFile]:
        out: list[DiscFile] = []
        self._directory(self.root_sector, self.root_size, "", out)
        return sorted(out, key=lambda f: f.path.lower())

    def read(self, f: DiscFile) -> bytes:
        at = self._offset(f.sector)
        if at + f.size > len(self._map):
            raise XdvdfsError(f"{f.path} runs past the end of the image")
        return bytes(self._map[at:at + f.size])

    def copy_to(self, f: DiscFile, dest: Path, hasher=None) -> None:
        """Write one file unchanged to dest (via a .part file), feeding hasher if given."""
        at = self._offset(f.sector)
        if at + f.size > len(self._map):
            raise XdvdfsError(f"{f.path} runs past the end of the image")
        dest.parent.mkdir(parents=True, exist_ok=True)
        part = dest.with_name(dest.name + ".part")
        with part.open("wb") as out:
            done = 0
            while done < f.size:
                n = min(8 << 20, f.size - done)
                chunk = self._map[at + done:at + done + n]
                out.write(chunk)
                if hasher is not None:
                    hasher.update(chunk)
                done += n
        part.replace(dest)
