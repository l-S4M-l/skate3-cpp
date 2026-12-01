"""make_replay.py STEM FIRST LAST OUT.txt [LEAD] -> a port --script-input file: a LEAD-tick run-up (spawn LEAD ticks back
along TU3's travel at FIRST, 'launch' at TU3's speed and heading at tick 0 and again at LEAD - 1), then TU3's pads from
FIRST..LAST at ticks LEAD... Prints the --spawn / --spawn-yaw args (y - 1: the deck drops 1 m; yaw = the travel heading:
TU3Trace yaw_deg is 180 degrees from the port's deck +Z while riding forward)."""
import csv, math, os, sys
root = r"M:\Skate 3 Modding and saves\Native build\Skate3Recomp-Windows\Mods\TU3Trace\recordings"
stem, first, last, out = sys.argv[1], int(sys.argv[2]), int(sys.argv[3]), sys.argv[4]
lead = int(sys.argv[5]) if len(sys.argv) > 5 else 40
rows = list(csv.DictReader(open(os.path.join(root, stem + ".trace.tsv"), encoding="utf-8", errors="replace"), delimiter="\t"))
pads = {}
for line in open(os.path.join(root, stem + ".script.txt"), encoding="utf-8", errors="replace"):
    p = line.split()
    if len(p) >= 2 and p[1] == "pad" and p[0].isdigit():
        pads[int(p[0])] = " ".join(p[1:])
r = rows[first]
vx, vz, speed = float(r['vx']), float(r['vz']), float(r['speed'])
heading = math.degrees(math.atan2(vx, vz))
with open(out, "w", newline="\n") as f:
    f.write(f"# TU3 recording {stem} rows {first}..{last} (make_replay.py, lead {lead}): run-up at TU3's speed, then TU3's pads\n")
    f.write(f"0 launch {speed:.4f} {heading:.3f}\n")
    if lead > 1:
        f.write(f"{lead - 1} launch {speed:.4f} {heading:.3f}\n")
    for t in range(first, last + 1):
        if t in pads:
            f.write(f"{t - first + lead} {pads[t]}\n")
    f.write(f"{last - first + 1 + lead} end\n")
back = lead / 60.0
print(f"--spawn {float(r['x']) - vx * back:.3f},{float(r['y']) - 1:.3f},{float(r['z']) - vz * back:.3f} --spawn-yaw {heading:.2f}")
