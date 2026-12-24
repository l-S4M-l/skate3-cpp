#!/usr/bin/env python3
"""The board's bodies and forces around the engine step: CE against a TU3 blocks recording (research/PHYSICS_PARITY.md).

  tu3_words.py make REC_DIR OUT [--first LINE] [--last LINE] [--advance 120]
        REC_DIR's bodies before (phase 6) and after (phase 0) every step of the replayed line, for the viewer's --tu3-force
  tu3_words.py diff REC_DIR CE_WORDS [--first A] [--last B] [--advance 120] [--all] [--forces]
        per line tick: the error of the deck after the step (velocity m/s, angular rad/s, pitch deg) and of what went into it
        (acceleration and angular acceleration, the queued forces included), then the ticks and force tags that differ most

A line tick is the script's (the trace's replay_tick); CE's lab tick = line + --advance. With --tu3-force in the CE run every
number is ONE tick's error; without it, the drift."""
import argparse, glob, math, struct, sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import tu3_blocks

BODIES = ["body0", "body1", "body2", "body3", "body4", "body5", "deck"]
TAGS = {1: "lateral", 2: "drag", 3: "push", 4: "front foot", 5: "rear foot", 6: "speed", 8: "pump", 9: "slide", 15: "collision", 16: "contact", 19: "mount"}


def line_ticks(rec):
    rows = open(glob.glob(rec + "/*.trace.tsv")[0], encoding="utf-8", errors="replace").read().splitlines()
    h = rows[0].lstrip("#").split("\t")
    i, j, k = h.index("replay_tick"), h.index("tick"), h.index("phys")
    zero, state = None, {}
    for r in rows[1:]:
        c = r.split("\t")
        try:
            line = int(c[i])
        except ValueError:
            continue
        if line == 0 and zero is None:
            zero = int(c[j])
        state[line] = c[k]
    return zero, state


def tu3(rec, first, last):
    """line -> {pre, post: 7 x 44 words, forces: [(tag, force, point)], state}"""
    zero, state = line_ticks(rec)
    out = {}
    for s in tu3_blocks.BlocksFile(glob.glob(rec + "/*.blocks.bin")[0]).snapshots():
        line = s.tick - zero
        if line < first:
            continue
        if line > last:
            break
        if s.phase not in (0, 6):
            continue
        t = out.setdefault(line, {"state": state.get(line)})
        t["pre" if s.phase == 6 else "post"] = [struct.unpack_from(">44I", s.get(b)[1]) if s.get(b)[1] is not None else None for b in BODIES]
        if s.phase == 6:
            addr, board = s.get("skateboard")
            begin, end = struct.unpack_from(">2I", board, 0x140)
            t["forces"] = []
            for o in range(begin - addr, end - addr, 48):
                if 0 <= o <= len(board) - 48:
                    t["forces"].append((struct.unpack_from(">I", board, o)[0], struct.unpack_from(">3f", board, o + 16), struct.unpack_from(">3f", board, o + 32)))
    return {k: v for k, v in out.items() if "pre" in v and "post" in v and None not in v["pre"] and None not in v["post"]}


def ce(path, advance):
    b, at, out = Path(path).read_bytes(), 0, {}

    def take(fmt):
        nonlocal at
        v = struct.unpack_from("<" + fmt, b, at)
        at += struct.calcsize("<" + fmt)
        return v

    while at + 16 + 7 * 176 < len(b):
        tick, state, t0, t1 = take("IIff")
        try:
            r = {"state": state, "trucks": (t0, t1), "pre": [take("44I") for _ in range(7)]}
            r["forces"] = [(take("I")[0], take("3f"), take("3f")) for _ in range(take("I")[0])]
            r["post"] = [take("44I") for _ in range(7)]
            r["contacts"] = [(take("I")[0], take("3f"), take("3f"), take("3f")) for _ in range(take("I")[0])]
            r["parts"] = [take("16I") for _ in range(24)]
        except struct.error:  # the last record of a run that was stopped
            break
        out[tick - advance] = r
    return out


def fl(words, a, n=3):
    return struct.unpack("<%df" % n, struct.pack("<%dI" % n, *words[a:a + n]))


def sub(a, b):
    return [x - y for x, y in zip(a, b)]


def norm(a):
    return math.sqrt(sum(x * x for x in a))


def with_forces(deck, forces, inverse_mass, y):
    """82C037DC on a copy: the queued forces into the accumulators."""
    f, t = list(fl(deck, 36)), list(fl(deck, 40))
    X, Y, Z = fl(deck, 16), fl(deck, 20), fl(deck, 24)
    full, split = fl(deck, 28), fl(deck, 32)
    inertia = [full, (full[1], split[1], split[2]), (full[2], split[2], split[0])]
    for _, force, p in forces:
        arm = [X[i] * p[0] + Y[i] * (p[1] + y) + Z[i] * p[2] for i in range(3)]
        torque = [arm[1] * force[2] - arm[2] * force[1], arm[2] * force[0] - arm[0] * force[2], arm[0] * force[1] - arm[1] * force[0]]
        for i in range(3):
            f[i] += force[i] * inverse_mass
            t[i] += sum(inertia[k][i] * torque[k] for k in range(3))
    return f, t


def pitch(deck):
    return math.degrees(math.asin(max(-1, min(1, fl(deck, 24)[1]))))


def make(a):
    t = tu3(a.rec, a.first, a.last)
    first = min(t)
    last = first
    while last + 1 in t:
        last += 1
    with open(a.out, "wb") as f:
        f.write(struct.pack("<2I", first + a.advance, last - first + 1))
        for line in range(first, last + 1):
            for which in ("pre", "post"):
                for body in t[line][which]:
                    f.write(struct.pack("<44I", *body))
    print("%s: line ticks %d..%d" % (a.out, first, last))


def diff(a):
    t, c = tu3(a.rec, a.first, a.last), ce(a.out, a.advance)
    lines = sorted(set(t) & set(c))
    tags, rows = {}, []
    for line in lines:
        T, C = t[line], c[line]
        f, w = with_forces(C["pre"][6], C["forces"], a.inverse_mass, a.y)
        dv, dw = sub(fl(C["post"][6], 8), fl(T["post"][6], 8)), sub(fl(C["post"][6], 12), fl(T["post"][6], 12))
        df, dt = sub(f, fl(T["pre"][6], 36)), sub(w, fl(T["pre"][6], 40))
        pv, pw = sub(fl(C["pre"][6], 8), fl(T["pre"][6], 8)), sub(fl(C["pre"][6], 12), fl(T["pre"][6], 12))
        rows.append((line, T["state"], C["state"], norm(dv), norm(dw), pitch(C["post"][6]) - pitch(T["post"][6]), norm(pv), norm(pw), norm(df), norm(dt), dv, df, dt))
        for tag in set(x[0] for x in T["forces"]) | set(x[0] for x in C["forces"]):
            total = lambda s: [sum(x[1][i] for x in s["forces"] if x[0] == tag) for i in range(3)]
            e = norm(sub(total(C), total(T)))
            tags.setdefault(tag, []).append((e, line, total(T), total(C)))
    print("line  TU3 CE | after the step: dv m/s  dw rad/s  dpitch | going in: dv  dw  dF m/s2  dT rad/s2")
    show = rows if a.all else sorted(sorted(rows, key=lambda r: -(r[3] + r[4] * 0.2))[:a.top])
    for r in show:
        print("%4d  %s %3d | %7.4f %7.4f %+6.3f | %7.4f %7.4f %8.3f %8.3f" % r[:10])
    print("force tags, largest differences (N): TU3 -> CE")
    for tag in sorted(tags):
        worst = sorted(tags[tag], reverse=True)[:a.per_tag]
        print("  %2d %-10s mean %.3f max %.3f  " % (tag, TAGS.get(tag, "?"), sum(x[0] for x in tags[tag]) / len(tags[tag]), worst[0][0]) +
              "; ".join("%d (%.1f %.1f %.1f)->(%.1f %.1f %.1f)" % (x[1], *x[2], *x[3]) for x in worst if x[0] > 0.05))


p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
p.add_argument("cmd", choices=["make", "diff"]); p.add_argument("rec"); p.add_argument("out")
p.add_argument("--first", type=int, default=0); p.add_argument("--last", type=int, default=100000); p.add_argument("--advance", type=int, default=120)
p.add_argument("--all", action="store_true"); p.add_argument("--top", type=int, default=25); p.add_argument("--per-tag", type=int, default=4)
p.add_argument("--inverse-mass", type=float, default=1 / 6.0, help="the deck's (its inertia word 4)"); p.add_argument("--y", type=float, default=0.0, help="the force point's y offset")
if __name__ == "__main__":
    a = p.parse_args()
    {"make": make, "diff": diff}[a.cmd](a)
