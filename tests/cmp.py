#!/usr/bin/env python3
"""tests/cmp.py A.f32 B.f32: how far two golden runs are apart (0: the same, sample for sample)"""
import sys
import numpy as np
a = np.fromfile(sys.argv[1], dtype=np.float32)
b = np.fromfile(sys.argv[2], dtype=np.float32)
if a.size != b.size:
    print(f"length differs: {a.size} vs {b.size}")
    n = min(a.size, b.size); a = a[:n]; b = b[:n]
d = np.abs(a.astype(np.float64) - b)
diff = np.count_nonzero(d)
print(f"samples {a.size}, differing {diff}, max diff {d.max():.3e} ({20*np.log10(d.max()+1e-30):.1f} dBFS)")
if diff:
    i = int(np.argmax(d > 0)); print(f"first at frame {i//2} ({i//2/44100:.2f} s)")
