"""sweep.py make RUNS.txt OUTDIR N_FLAT N_SLOPE -> OUTDIR/cases.tsv + one script per case (launch 7 m/s, 70 ticks).
sweep.py analyse OUTDIR LOGPREFIX -> per case: grind ticks, family/kind/material, measured along-rail acceleration vs
the TU3 model a = g * sin(downhill) - |friction| / board mass (both from the run's own GRIND_FRICTION / POS lines)."""
import math, os, random, re, sys

def load_runs(path):
    out = []
    for line in open(path):
        p = line.split()
        out.append((int(p[0]), [float(x) for x in p[1:4]], [float(x) for x in p[4:7]], float(p[7]), float(p[8])))
    return out

def make(runs_path, outdir, n_flat, n_slope):
    os.makedirs(outdir, exist_ok=True)
    runs = load_runs(runs_path)
    rnd = random.Random(7)
    flat = [r for r in runs if abs(r[4]) < 1.0 and r[3] >= 8]
    slope = [r for r in runs if 5 <= abs(r[4]) <= 15 and r[3] >= 8]
    pick = rnd.sample(flat, min(n_flat, len(flat))) + rnd.sample(slope, min(n_slope, len(slope)))
    with open(os.path.join(outdir, "cases.tsv"), "w", newline="\n") as f:
        for i, (owner, s, e, n, sl) in enumerate(pick):
            if s[1] < e[1]: s, e = e, s  # start at the high end (downhill)
            d = [(e[k] - s[k]) / n for k in range(3)]
            h = math.hypot(d[0], d[2])
            heading = math.degrees(math.atan2(d[0], d[2]))
            p = [s[k] + d[k] * 1.0 for k in range(3)]
            for variant, yaw in (("along", heading), ("across", heading + 90.0)):
                name = f"c{i:02d}{'L' if variant == 'along' else 'X'}"
                with open(os.path.join(outdir, name + ".txt"), "w", newline="\n") as g:
                    g.write(f"# owner {owner} {variant}: launch 7 m/s along the run\n0 launch 7 {heading:.3f}\n70 end\n")
                f.write(f"{name}\t{owner}\t{variant}\t{p[0]:.3f},{p[1] + 0.08 - 1.0:.3f},{p[2]:.3f}\t{yaw:.2f}\t"
                        f"{d[0]:.5f},{d[1]:.5f},{d[2]:.5f}\t{n:.1f}\t{math.degrees(math.asin(-d[1])):.2f}\n")

def analyse(outdir, logdir, prefix):
    g = 9.81
    print("case  owner variant slope | grind ticks fam kind mat | v0 -> v1 | a_meas a_model resid (m/s2) | |F| mean")
    for line in open(os.path.join(outdir, "cases.tsv")):
        name, owner, variant, spawn, yaw, dirs, n, slope = line.rstrip("\n").split("\t")
        d = [float(x) for x in dirs.split(",")]
        log = os.path.join(logdir, f"{prefix}{name}.log")
        if not os.path.exists(log):
            continue
        pos, fr, mass = {}, {}, 11.56
        for l in open(log, encoding="utf-8", errors="replace"):
            m = re.match(r"POS tick (\d+) \| deck \S+ velocity ([-\d.e]+),([-\d.e]+),([-\d.e]+) .* state (\d+)", l)
            if m:
                pos[int(m.group(1))] = ([float(m.group(i)) for i in (2, 3, 4)], m.group(5))
            m = re.match(r"GRIND_FRICTION tick (\d+) state (\d+) family (\d+) kind (\d+) material (\d+) .*\|F\| ([-\d.e]+) total_mass ([-\d.e]+)", l)
            if m:
                fr[int(m.group(1))] = (m.group(3), m.group(4), m.group(5), float(m.group(6)))
                mass = float(m.group(7))
        ticks = sorted(t for t in fr if t in pos and t + 1 in pos and pos[t + 1][1].startswith("40"))
        # longest consecutive grind block, skipping its first 3 ticks
        best, cur = [], []
        for t in ticks:
            if cur and t != cur[-1] + 1:
                best = max(best, cur, key=len); cur = []
            cur.append(t)
        best = max(best, cur, key=len)[3:-2]  # skip the entry ticks and the exit / runout tick
        if len(best) < 8:
            print(f"{name} {owner} {variant:6s} {float(slope):5.1f} | grind ticks {len(best)} (too short)")
            continue
        along = lambda t: sum(pos[t][0][k] * d[k] for k in range(3))
        t0, t1 = best[0], best[-1] + 1
        a_meas = (along(t1) - along(t0)) / ((t1 - t0) / 60.0)
        fmean = sum(fr[t][3] for t in best) / len(best)
        a_model = g * (-d[1]) - fmean / mass
        fams = sorted(set(fr[t][0] for t in best)); kinds = sorted(set(fr[t][1] for t in best)); mats = sorted(set(fr[t][2] for t in best))
        print(f"{name} {owner} {variant:6s} {float(slope):5.1f} | {len(best):3d} {'/'.join(fams):5s} {'/'.join(kinds):3s} {'/'.join(mats):5s} | "
              f"{along(t0):5.2f} -> {along(t1):5.2f} | {a_meas:6.2f} {a_model:6.2f} {a_meas - a_model:6.2f} | {fmean:5.1f}")

if __name__ == "__main__":
    if sys.argv[1] == "make":
        make(sys.argv[2], sys.argv[3], int(sys.argv[4]), int(sys.argv[5]))
    else:
        analyse(sys.argv[2], sys.argv[3], sys.argv[4])
