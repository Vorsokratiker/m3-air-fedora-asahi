#!/usr/bin/env python3
"""ppmcmp.py A.ppm B.ppm MAXDIFF: compare two P6 images channel by channel."""
import sys


def load(path):
    with open(path, "rb") as f:
        if f.readline().strip() != b"P6":
            sys.exit(f"{path}: not a P6 image")
        size = tuple(map(int, f.readline().split()))
        f.readline()
        return size, f.read()


(sa, a), (sb, b) = load(sys.argv[1]), load(sys.argv[2])
limit = int(sys.argv[3])
if sa != sb or len(a) != len(b):
    sys.exit(f"FAIL sizes differ: {sa} and {sb}")
diffs = [abs(x - y) for x, y in zip(a, b)]
over = [i for i, d in enumerate(diffs) if d > limit]
print(f"max difference {max(diffs)}, {len(over)} channels over {limit}")
for i in over[:5]:
    p = i // 3
    print(f"  x={p % sa[0]} y={p // sa[0]} channel {i % 3}: {a[i]} and {b[i]}")
print("FAIL images" if over else "PASS images")
sys.exit(bool(over))
