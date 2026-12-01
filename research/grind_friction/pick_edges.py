"""pick_edges.py LOG -> straight grind runs (owner, start, end, length, slope) from GRIND_EDGE lines: consecutive collinear
primitives of one owner merged; prints runs >= 6 m, sorted by slope, as 'owner sx sy sz ex ey ez length slope_deg'."""
import math, re, sys, collections
edges = collections.defaultdict(list)
for line in open(sys.argv[1], encoding="utf-8", errors="replace"):
    m = re.match(r"GRIND_EDGE owner (\d+) start ([-\d.]+) ([-\d.]+) ([-\d.]+) end ([-\d.]+) ([-\d.]+) ([-\d.]+) length ([-\d.]+)", line)
    if m:
        v = [float(x) for x in m.groups()[1:7]]
        edges[int(m.group(1))].append((v[:3], v[3:6]))
def unit(a, b):
    d = [b[i] - a[i] for i in range(3)]
    n = math.sqrt(sum(x * x for x in d)) or 1.0
    return [x / n for x in d], n
runs = []
for owner, segs in edges.items():
    cur = None
    for s, e in segs:
        d, n = unit(s, e)
        if cur and math.dist(cur[1], s) < 0.02:
            cd, _ = unit(cur[0], cur[1])
            if sum(cd[i] * d[i] for i in range(3)) > 0.999:
                cur = (cur[0], e); continue
        if cur: runs.append((owner, cur))
        cur = (s, e)
    if cur: runs.append((owner, cur))
out = []
for owner, (s, e) in runs:
    d, n = unit(s, e)
    if n < 6: continue
    slope = math.degrees(math.asin(max(-1, min(1, d[1]))))
    out.append((slope, owner, s, e, n))
out.sort()
for slope, owner, s, e, n in out:
    print(owner, *(f"{x:.2f}" for x in s), *(f"{x:.2f}" for x in e), f"{n:.1f}", f"{slope:.1f}")
