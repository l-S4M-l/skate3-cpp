"""Which packet words feed an AEMS class's voice properties (default: 5 = FXWET, the env-bus send; 8 = dry).

Reads an ABKC bank (extract it with skate3_big_extract from audiofiles.big; banks stay in ignored private/ or a
scratch folder), finds every module exported as CLASS, walks its program's copy pairs backwards from each Player
node's property record, and prints the packet words (w0..wN) and template constants that reach it. A record fed by
no word is a template constant (e.g. 0: the class never sends to the reverb).

Cross-checked 2026-11-10 against TU3's named Csis structs (Class_FlipsStruct +0x8 wet_Level = w2,
Rolling_Rattle_ClassStruct +0x1C wetLevel = w7, Class_rollingStruct +0x20 wetLevel = w8, C_body_slideStruct
+0x18 common_parms_WetFX = w6, ...).

usage: python tools/aems_wet_trace.py BANK.abk CLASS [PROPERTY ...]
"""
import struct
import sys


def main():
    if len(sys.argv) < 3:
        print(__doc__)
        return 2
    d = open(sys.argv[1], 'rb').read()
    cls = sys.argv[2]
    props = [int(p) for p in sys.argv[3:]] or [5, 8]
    u8 = lambda o: d[o]
    u16 = lambda o: struct.unpack('>H', d[o:o + 2])[0]
    u32 = lambda o: struct.unpack('>I', d[o:o + 4])[0]
    i32 = lambda o: struct.unpack('>i', d[o:o + 4])[0]
    if d[:4] != b'ABKC':
        print('not an ABKC bank')
        return 1

    iface = u32(0x38)
    handles = []
    for i in range(u32(iface)):
        e = iface + 4 + 12 * i
        h, name_at, kind = u32(e), u32(e + 4), u32(e + 8) >> 24
        if kind != 1 or name_at + 4 >= len(d):
            continue
        if d[name_at + 4:d.index(b'\0', name_at + 4)].decode('latin1') == cls:
            handles.append(h)
    if not handles:
        print('no class', cls)
        return 1

    for ordinal, handle in enumerate(handles):
        at = u32(0x1C)
        for _ in range(u16(0x0A)):
            if at + 4 == handle:
                break
            at += 0x3C + 4 * (u8(at + 0x24) + u8(at + 0x27))
        globals_ = u16(at + 0x20)
        has_dtor = u8(at + 0x25) != 0
        code_at, tmpl_at, tmpl_size = u32(at + 0x28), u32(at + 0x2C), u32(at + 0x30)
        mem = d[tmpl_at:tmpl_at + tmpl_size]
        m32 = lambda o: struct.unpack('>i', mem[o:o + 4])[0] if o + 4 <= len(mem) else 0
        cdata = 24 + (20 if has_dtor else 0) + globals_ * 28
        words = {cdata + 20 + 4 * k: k for k in range(mem[cdata + 16])}

        ops, pc, block = [], code_at, 24
        while u8(pc) != 255:
            n = u8(pc + 1)
            ops.append((u8(pc), block, [(i32(pc + 4 + 8 * p), i32(pc + 8 + 8 * p)) for p in range(n)]))
            block += i32(pc + 4 + 8 * n)
            pc += 8 + 8 * n
        starts = sorted({b for _, b, _ in ops})
        end_of = {b: (later[0] if (later := [x for x in starts if x > b]) else tmpl_size) for b in starts}
        writers = {}
        for code, b, copies in ops:
            for src, dst in copies:
                writers.setdefault(b + dst, []).append((code, b, src))

        def inputs_of(b):
            return [a for a in writers if b <= a < end_of[b]] + [a for a in words if b <= a < end_of[b]]

        def trace(addr, seen, out):
            if addr in seen:
                return
            seen.add(addr)
            if addr in words:
                out.add('w%d' % words[addr])
                return
            if addr not in writers:
                out.add('const %d' % m32(addr))
                return
            for code, b, src in writers[addr]:
                if src != -1 and b + src in words:  # a straight copy of a packet word
                    out.add('w%d' % words[b + src])
                    continue
                deps = inputs_of(b)  # the op's result (src -1) or a slot of its block
                if not deps:
                    out.add('const op%d' % code)
                for a in deps:
                    trace(a, seen, out)

        players = [b for code, b, _ in ops if code == 27]
        print('%s module %d: %d packet words, %d Player nodes' % (cls, ordinal, len(words), len(players)))
        for b in players:
            records = [(mem[b + 28 + 12 * k], b + 28 + 12 * k + 8) for k in range(mem[b + 14])]
            for prop in props:
                hits = [a for r, a in records if r == prop]
                if not hits:
                    print('  player@%d property %d: no record' % (b, prop))
                for a in hits:
                    out = set()
                    trace(a, set(), out)
                    print('  player@%d property %d <- %s' % (b, prop, ', '.join(sorted(out)) or 'nothing'))
    return 0


if __name__ == '__main__':
    sys.exit(main())
