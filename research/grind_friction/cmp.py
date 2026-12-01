import csv, os, sys, re, math
root = r"M:\Skate 3 Modding and saves\Native build\Skate3Recomp-Windows\Mods\TU3Trace\recordings"
log, stem, first, lead = sys.argv[1], sys.argv[2], int(sys.argv[3]), int(sys.argv[4])
a, b = int(sys.argv[5]), int(sys.argv[6])
rows = list(csv.DictReader(open(os.path.join(root, stem + ".trace.tsv"), encoding="utf-8", errors="replace"), delimiter="\t"))
pos = {}; gm = {}
for line in open(log, encoding="utf-8", errors="replace"):
    m = re.match(r"POS tick (\d+) \| deck ([-\d.e]+),([-\d.e]+),([-\d.e]+) velocity ([-\d.e]+),([-\d.e]+),([-\d.e]+) .* state (\d+)", line)
    if m: pos[int(m.group(1))] = [float(x) for x in m.groups()[1:7]] + [m.group(8)]
    m = re.match(r"GRIND_MANAGER tick (\d+) state (\d+) family (\d+) entry (\d+) valid (\d+) flags1516 (\w+) kind (\d+)", line)
    if m: gm[int(m.group(1))] = m.groups()[1:]
print("row  | TU3 phys    x       y       z      speed   vy    | port tick phys    x       y       z      speed   vy   | gm fam valid kind")
for k in range(a, b + 1):
    r = rows[k]; t = 60 + lead + (k - first)
    p = pos.get(t)
    s = f"{k} | {r['phys']:>4} {float(r['x']):8.3f} {float(r['y']):7.3f} {float(r['z']):8.3f} {float(r['speed']):6.3f} {float(r['vy']):6.2f} | "
    if p: s += f"{t} {p[6]:>4} {p[0]:8.3f} {p[1]:7.3f} {p[2]:8.3f} {math.hypot(p[3],p[5]):6.3f} {p[4]:6.2f}"
    g = gm.get(t)
    if g: s += f" | {g[1]} {g[3]} {g[5]}"
    print(s)
