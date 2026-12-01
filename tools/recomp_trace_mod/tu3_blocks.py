#!/usr/bin/env python3
"""Reader for the TU3 trace mod's raw memory snapshots (recordings/tu3-<time>.blocks.bin).

The mod (tools/recomp_trace_mod/tu3_trace.cpp) stores whole guest objects (Player, Processed, the state object, Skeleton,
SkateboardBody, trajectory selector ...) after each update phase of the local Player, as full copies and differences.
This rebuilds them, so any field can be read from a recording after the fact. Guest values are big-endian.

  tu3_blocks.py info FILE
  tu3_blocks.py get FILE BLOCK OFFSET_HEX TYPE [COUNT] [--phase N|all] [--ticks A..B]
        TYPE: f32 u32 s32 u16 u8 hex.  One line per snapshot: tick, phase, address, values.
  tu3_blocks.py changes FILE BLOCK [--phase N|all] [--ticks A..B] [--limit N]
        the 4-byte words of BLOCK that changed between consecutive snapshots (offset: old -> new, hex and float)
  tu3_blocks.py find FILE BLOCK VALUE [--tol T] --tick T [--phase N]
        offsets in BLOCK holding the float VALUE at that snapshot (to locate a field)
  tu3_blocks.py dump FILE BLOCK TICK PHASE OUT
  tu3_blocks.py verify DIR
        self test: compare DIR/expected.tsv (written by tu3_trace_selftest.exe) with the rebuilt blocks

Phases: the numbers of the ini's phase_hook lines; 0 is the tick hook (the end of the tick, the row of the .trace.tsv).
As a module: BlocksFile(path).snapshots() yields Snapshot objects (tick, phase, player; .get(name) -> (address, bytes)).
"""
import argparse
import struct
import sys
from pathlib import Path

RECORD = struct.Struct("<BBBBIII")
TYPES = {"f32": (">f", 4), "u32": (">I", 4), "s32": (">i", 4), "u16": (">H", 2), "u8": (">B", 1), "hex": (">I", 4)}


class Block:
    def __init__(self, index, name, size, phases, chain):
        self.index, self.name, self.size, self.phases, self.chain = index, name, size, phases, chain
        self.data = bytearray(size)
        self.addr = 0
        self.present = False     # False until the first full copy, and while the object is missing
        self.changed = False     # a record of this block arrived in the current snapshot
        self.payload_bytes = 0
        self.records = 0


class Snapshot:
    """The blocks as they were after one phase of one tick. Valid until the next snapshot is read."""

    def __init__(self, tick, phase, player, blocks, by_name):
        self.tick, self.phase, self.player, self.blocks, self._by_name = tick, phase, player, blocks, by_name

    def captured(self, block):
        return bool((block.phases >> self.phase) & 1)

    def get(self, name):
        """(address, bytes) of a block, or (address, None) while the object is missing."""
        b = self._by_name[name]
        return b.addr, (b.data if b.present else None)

    def value(self, name, offset, kind="f32"):
        b = self._by_name[name]
        if not b.present:
            return None
        fmt, _ = TYPES[kind]
        return struct.unpack_from(fmt, b.data, offset)[0]


class BlocksFile:
    def __init__(self, path):
        self.path = Path(path)
        self.f = open(self.path, "rb")
        if self.f.read(8) != b"TU3BLK01":
            raise ValueError("%s: not a tu3_trace blocks file" % path)
        (n,) = struct.unpack("<I", self.f.read(4))
        self.header = self.f.read(n).decode("utf-8", "replace")
        self.blocks, self.phases = [], {}
        for line in self.header.splitlines():
            p = line.split(" ", 5)
            if p[0] == "block":
                self.blocks.append(Block(int(p[1]), p[2], int(p[3], 16), int(p[4], 16), p[5] if len(p) > 5 else ""))
            elif p[0] == "phase":
                self.phases[int(p[1])] = " ".join(p[2:])
        self.by_name = {b.name: b for b in self.blocks}
        self.start = self.f.tell()

    def snapshots(self):
        """Yield a Snapshot after every captured phase, in file order."""
        f = self.f
        f.seek(self.start)
        for b in self.blocks:
            b.present, b.changed, b.addr, b.payload_bytes, b.records = False, False, 0, 0, 0
        current = None
        while True:
            head = f.read(RECORD.size)
            if len(head) < RECORD.size:
                break
            kind, index, phase, flags, tick, addr, length = RECORD.unpack(head)
            payload = f.read(length) if length else b""
            if len(payload) < length:
                break  # a recording cut off in the middle of a record
            if kind == 2:
                if current is not None:
                    yield current
                for b in self.blocks:
                    b.changed = False
                current = Snapshot(tick, phase, addr, self.blocks, self.by_name)
                continue
            if kind != 1 or index >= len(self.blocks):
                raise ValueError("bad record type %d / block %d at %d" % (kind, index, f.tell()))
            b = self.blocks[index]
            b.changed = True
            b.records += 1
            b.payload_bytes += length
            b.addr = addr
            if flags & 2:
                b.present = False
            elif flags & 1:
                if length != b.size:
                    raise ValueError("full copy of %s has %d bytes, expected %d" % (b.name, length, b.size))
                b.data[:] = payload
                b.present = True
            else:
                pos = at = 0
                while at < length:
                    skip, count = struct.unpack_from("<HH", payload, at)
                    at += 4
                    pos += skip
                    b.data[pos:pos + count] = payload[at:at + count]
                    at += count
                    pos += count
                if pos > b.size:
                    raise ValueError("difference of %s runs past the block" % b.name)
        if current is not None:
            yield current


def parse_ticks(text):
    if not text:
        return 0, 1 << 62
    a, _, b = text.partition("..")
    return int(a or 0), int(b) if b else (int(a) if ".." not in text else 1 << 62)


def want(snap, phase, lo, hi):
    return lo <= snap.tick <= hi and (phase == "all" or snap.phase == int(phase))


def fnv(data):
    h = 2166136261
    for c in data:
        h = ((h ^ c) * 16777619) & 0xFFFFFFFF
    return h


def cmd_info(a):
    bf = BlocksFile(a.file)
    ticks, per_phase, last = set(), {}, None
    for s in bf.snapshots():
        ticks.add(s.tick)
        per_phase[s.phase] = per_phase.get(s.phase, 0) + 1
        last = s
    print(bf.header.rstrip())
    print("ticks %d (%s..%s), snapshots per phase: %s" % (len(ticks), min(ticks, default="-"), max(ticks, default="-"),
                                                      " ".join("%d=%d" % kv for kv in sorted(per_phase.items()))))
    total = sum(b.payload_bytes + 16 * b.records for b in bf.blocks)
    for b in bf.blocks:
        print("  %-12s size %6X  records %8d  bytes %10d  %5.1f %%  last address %08X%s" % (
            b.name, b.size, b.records, b.payload_bytes + 16 * b.records, 100.0 * (b.payload_bytes + 16 * b.records) / max(total, 1), b.addr,
            "" if b.present else "  (missing at the end)"))
    if ticks:
        print("file %d bytes, %.1f KB per tick" % (bf.path.stat().st_size, bf.path.stat().st_size / 1024.0 / len(ticks)))


def cmd_get(a):
    bf = BlocksFile(a.file)
    lo, hi = parse_ticks(a.ticks)
    fmt, width = TYPES[a.type]
    offset = int(a.offset, 16)
    print("tick\tphase\taddress\t" + "\t".join("%s+%X" % (a.block, offset + i * width) for i in range(a.count)))
    for s in bf.snapshots():
        if not want(s, a.phase, lo, hi) or not s.captured(bf.by_name[a.block]):
            continue
        addr, data = s.get(a.block)
        if data is None:
            print("%d\t%d\t-\tmissing" % (s.tick, s.phase))
            continue
        vals = [struct.unpack_from(fmt, data, offset + i * width)[0] for i in range(a.count)]
        text = ["%08X" % v if a.type == "hex" else ("%.9g" % v if a.type == "f32" else str(v)) for v in vals]
        print("%d\t%d\t%08X\t%s" % (s.tick, s.phase, addr, "\t".join(text)))


def cmd_changes(a):
    bf = BlocksFile(a.file)
    lo, hi = parse_ticks(a.ticks)
    b = bf.by_name[a.block]
    prev, shown = None, 0
    for s in bf.snapshots():
        if not s.captured(b):
            continue
        addr, data = s.get(a.block)
        if data is None:
            prev = None
            continue
        if prev is not None and want(s, a.phase, lo, hi) and b.changed:
            words = []
            for off in range(0, b.size - 3, 4):
                if data[off:off + 4] != prev[off:off + 4]:
                    o, n = struct.unpack_from(">I", prev, off)[0], struct.unpack_from(">I", data, off)[0]
                    words.append("+%X %08X->%08X (%.6g -> %.6g)" % (off, o, n, struct.unpack_from(">f", prev, off)[0], struct.unpack_from(">f", data, off)[0]))
            if words:
                print("tick %d phase %d %s @%08X: %d words" % (s.tick, s.phase, a.block, addr, len(words)))
                for w in words[:a.limit]:
                    print("    " + w)
                shown += 1
        prev = bytes(data)
    if not shown:
        print("no changes in that range")


def cmd_find(a):
    bf = BlocksFile(a.file)
    for s in bf.snapshots():
        if s.tick != a.tick or s.phase != a.phase:
            continue
        addr, data = s.get(a.block)
        if data is None:
            print("missing")
            return
        for off in range(0, len(data) - 3, 4):
            v = struct.unpack_from(">f", data, off)[0]
            if abs(v - a.value) <= a.tol:
                print("+%X (%08X) = %.9g" % (off, addr + off, v))
        return
    print("no such snapshot")


def cmd_dump(a):
    bf = BlocksFile(a.file)
    for s in bf.snapshots():
        if s.tick == a.tick and s.phase == a.phase:
            addr, data = s.get(a.block)
            if data is None:
                print("missing")
                return
            Path(a.out).write_bytes(bytes(data))
            print("%s at %08X, %d bytes -> %s" % (a.block, addr, len(data), a.out))
            return
    print("no such snapshot")


def cmd_verify(a):
    root = Path(a.dir)
    expected = {}
    for line in (root / "expected.tsv").read_text().splitlines():
        file, tick, phase, name, addr, h = line.split("\t")
        expected.setdefault(file, {}).setdefault((int(tick), int(phase)), []).append((name, addr, h))
    checked = bad = 0
    for file, snaps in sorted(expected.items()):
        bf = BlocksFile(root / "recordings" / (file + ".blocks.bin"))
        seen = set()
        for s in bf.snapshots():
            key = (s.tick, s.phase)
            seen.add(key)
            for name, addr, h in snaps.get(key, []):
                got_addr, data = s.get(name)
                got = "missing" if data is None else "%08X" % fnv(data)
                checked += 1
                if got != h or (data is not None and "%08X" % got_addr != addr):
                    bad += 1
                    if bad <= 10:
                        print("MISMATCH %s tick %d phase %d %s: expected %s @%s, got %s @%08X" % (file, s.tick, s.phase, name, h, addr, got, got_addr))
        lost = set(snaps) - seen
        if lost:
            bad += len(lost)
            print("MISSING SNAPSHOTS in %s: %d, first %s" % (file, len(lost), sorted(lost)[:3]))
        rows = sum(1 for _ in open(root / "recordings" / (file + ".trace.tsv"))) - 1
        print("%s: %d snapshots, %d trace rows, %d bytes" % (file, len(seen), rows, bf.path.stat().st_size))
    print("verify: %d block captures checked, %d bad" % (checked, bad))
    return 1 if bad or not checked else 0


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = p.add_subparsers(dest="cmd", required=True)
    s = sub.add_parser("info"); s.add_argument("file"); s.set_defaults(fn=cmd_info)
    s = sub.add_parser("get"); s.add_argument("file"); s.add_argument("block"); s.add_argument("offset"); s.add_argument("type", choices=sorted(TYPES))
    s.add_argument("count", nargs="?", type=int, default=1); s.add_argument("--phase", default="0"); s.add_argument("--ticks", default=""); s.set_defaults(fn=cmd_get)
    s = sub.add_parser("changes"); s.add_argument("file"); s.add_argument("block"); s.add_argument("--phase", default="all"); s.add_argument("--ticks", default="")
    s.add_argument("--limit", type=int, default=40); s.set_defaults(fn=cmd_changes)
    s = sub.add_parser("find"); s.add_argument("file"); s.add_argument("block"); s.add_argument("value", type=float); s.add_argument("--tol", type=float, default=1e-4)
    s.add_argument("--tick", type=int, required=True); s.add_argument("--phase", type=int, default=0); s.set_defaults(fn=cmd_find)
    s = sub.add_parser("dump"); s.add_argument("file"); s.add_argument("block"); s.add_argument("tick", type=int); s.add_argument("phase", type=int); s.add_argument("out")
    s.set_defaults(fn=cmd_dump)
    s = sub.add_parser("verify"); s.add_argument("dir"); s.set_defaults(fn=cmd_verify)
    a = p.parse_args()
    sys.exit(a.fn(a) or 0)


if __name__ == "__main__":
    main()
