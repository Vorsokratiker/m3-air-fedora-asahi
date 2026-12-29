#!/usr/bin/env python3
"""Compare two render dumps of the drm shim (ASAHI_SHIM_VERBOSE=2) word by word.

    dumpcmp.py A B      prints every record word that differs"""
import re
import sys


def load(path):
    records = []
    for line in open(path, errors="replace"):
        for name, off, value in re.findall(r"([a-z][a-z -]*)\[([0-9a-f]+)\] ([0-9a-f]{8})", line):
            name, off = name.strip(), int(off, 16)
            if off == 0:
                records.append((name, {}))
            records[-1][1][off] = int(value, 16)
    return records


a, b = load(sys.argv[1]), load(sys.argv[2])
if [r[0] for r in a] != [r[0] for r in b]:
    print("records differ:", [r[0] for r in a], [r[0] for r in b])
for (name, x), (_, y) in zip(a, b):
    diff = [(o, x.get(o), y.get(o)) for o in sorted(x | y) if x.get(o) != y.get(o)]
    print(f"{name}: " + ("same" if not diff else ""))
    for o, p, q in diff:
        print(f"   {o:02x}: {p if p is None else f'{p:08x}'}  {q if q is None else f'{q:08x}'}")
