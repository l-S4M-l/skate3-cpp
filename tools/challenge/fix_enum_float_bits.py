#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""One-off repair of research/TU3_LUA_ENUMS.tsv (2026-11-14).

The table was parsed from Hex-Rays text of the BindEnum builders (`value.n = N`). For some constants the decompiler
printed the float's BIT PATTERN as an integer (e.g. 1100480512 = 0x41980000 = 19.0f) instead of the float. Those rows
are rewritten to the whole number the bits encode. A row is repaired only when its value is above 2**23 and the bits
decode to a whole number below 100000; anything else is left alone and reported.

Run from the repository root: python -B tools/challenge/fix_enum_float_bits.py
"""
import csv
import struct
from pathlib import Path

path = Path(__file__).resolve().parents[2] / 'research' / 'TU3_LUA_ENUMS.tsv'
with open(path, encoding='utf-8', newline='') as f:
    rows = list(csv.reader(f, delimiter='\t'))
fixed = 0
for row in rows[1:]:
    if len(row) < 5 or row[4] != 'number':
        continue
    value = int(row[3])
    if abs(value) <= 2 ** 23:
        continue
    decoded = struct.unpack('>f', struct.pack('>I', value & 0xFFFFFFFF))[0]
    if decoded == int(decoded) and 0 <= decoded < 100000:
        row[3] = str(int(decoded))
        if len(row) > 5:
            row[5] += '; value repaired from float bits 0x%08X' % (value & 0xFFFFFFFF)
        fixed += 1
    else:
        print('left alone:', row[:4])
with open(path, 'w', encoding='utf-8', newline='') as f:
    csv.writer(f, delimiter='\t', lineterminator='\n').writerows(rows)
print('repaired', fixed, 'rows')

# Sanity report: tables whose values are not 0..n-1 in order (these are worth a look).
tables = {}
for row in rows[1:]:
    if len(row) >= 5 and row[4] == 'number':
        tables.setdefault((row[0], row[1]), []).append((row[2], int(row[3])))
for (module, table), entries in tables.items():
    values = [v for _, v in entries]
    if values != list(range(len(values))):
        gaps = [(n, v) for i, (n, v) in enumerate(entries) if i == 0 and v != 0 or i > 0 and v != entries[i - 1][1] + 1]
        print('%s.%s: %d entries, not 0..n-1; breaks at %s' % (module, table, len(entries), gaps[:8]))
