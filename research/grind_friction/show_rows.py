import csv, os, sys, math
root = r"M:\Skate 3 Modding and saves\Native build\Skate3Recomp-Windows\Mods\TU3Trace\recordings"
stem, a, b = sys.argv[1], int(sys.argv[2]), int(sys.argv[3])
cols = sys.argv[4].split(',') if len(sys.argv) > 4 else ['phys','x','y','z','vx','vy','vz','speed','p400_x','p400_y','p400_z','com_vx','com_vy','com_vz','buttons','lx','ly','rx','ry','lt','rt']
rows = list(csv.DictReader(open(os.path.join(root, stem + '.trace.tsv'), encoding='utf-8', errors='replace'), delimiter='\t'))
print('row\t' + '\t'.join(cols) + '\t|v|\t|p400|')
for k in range(a, b + 1):
    r = rows[k]
    v = math.sqrt(sum(float(r[c])**2 for c in ('vx','vy','vz')))
    p = math.sqrt(sum(float(r[c])**2 for c in ('p400_x','p400_y','p400_z')))
    print(str(k) + '\t' + '\t'.join((f"{float(r[c]):.3f}" if c not in ('phys','buttons','proc_2468','proc_2472','proc_2476','phys_mode') else r[c]) for c in cols) + f"\t{v:.3f}\t{p:.3f}")
