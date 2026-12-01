import csv, glob, os, math, sys
root = r"M:\Skate 3 Modding and saves\Native build\Skate3Recomp-Windows\Mods\TU3Trace\recordings"
G = {'400':'50-50','401':'boardslide','402':'tipslide','403':'5-0','404':'backslash','405':'darkslide'}
for path in sorted(glob.glob(os.path.join(root, '*.trace.tsv'))):
    stem = os.path.basename(path)[:-10]
    rows = list(csv.DictReader(open(path, encoding='utf-8', errors='replace'), delimiter='\t'))
    i = 0
    n = len(rows)
    while i < n:
        p = rows[i]['phys']
        if p in G:
            j = i
            while j < n and rows[j]['phys'] in G: j += 1
            if j - i >= 20:
                a, b = rows[i], rows[j-1]
                dx = float(b['x'])-float(a['x']); dy=float(b['y'])-float(a['y']); dz=float(b['z'])-float(a['z'])
                hor = math.hypot(dx, dz)
                fams = []
                for k in range(i, j):
                    if not fams or fams[-1][0] != rows[k]['phys']: fams.append([rows[k]['phys'], 0])
                    fams[-1][1] += 1
                print(f"{stem} rows {i}..{j-1} ({j-i}) mode {a['phys_mode']} {' '.join(G[f]+'x'+str(c) for f,c in fams)} "
                      f"speed {float(a['speed']):.2f}->{float(b['speed']):.2f} slope {math.degrees(math.atan2(dy, hor)) if hor>0.01 else 0:.1f}deg dist {hor:.1f} "
                      f"at {float(a['x']):.1f},{float(a['y']):.1f},{float(a['z']):.1f} prev {rows[i-1]['phys']} next {rows[j]['phys'] if j<n else '-'}")
            i = j
        else:
            i += 1
