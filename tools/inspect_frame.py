#!/usr/bin/env python3
"""Text-only image inspector. Usage: inspect_frame.py A.png [B.png]"""
import sys
import numpy as np
from PIL import Image

def load(p):
    return np.asarray(Image.open(p).convert("RGB"), dtype=np.int16)

def describe(a):
    h, w, _ = a.shape
    flat = a.reshape(-1, 3)
    uniq, counts = np.unique(flat, axis=0, return_counts=True)
    gray = a.mean(axis=2)
    # flat_frac: share of pixels nearly equal to their right neighbor.
    # Real UI/game art has large coherent regions (high); noise is low.
    flat_frac = (np.abs(np.diff(gray, axis=1)) < 8).mean()
    edge = (np.abs(np.diff(gray, axis=1)) > 40).mean()
    print(f"size={w}x{h} unique_colors={len(uniq)} "
          f"dominant_color_frac={counts.max()/len(flat):.3f} "
          f"flat_frac={flat_frac:.3f} edge_density={edge:.4f}")
    print("hint: flat_frac < 0.3 with many unique colors suggests noise or "
          "wrong tiling; dominant_color_frac > 0.95 suggests an empty frame")
    # 24x64 ASCII luminance map so you can see layout without opening the image
    chars = " .:-=+*#%@"
    print("ascii map:")
    for r in range(24):
        row = ""
        for c in range(64):
            blk = gray[r*h//24:(r+1)*h//24, c*w//64:(c+1)*w//64]
            row += chars[min(9, int(blk.mean() / 25.6))]
        print(row)

def compare(a, b):
    if a.shape != b.shape:
        print(f"shape differs: {a.shape} vs {b.shape}")
        return
    d = np.abs(a - b).mean(axis=2)
    ys, xs = np.where(d > 30)
    print(f"mean_abs_diff={d.mean():.4f} pixels_gt_30_ratio={(d > 30).mean():.4f}")
    if len(ys):
        print(f"changed_bbox x={xs.min()}..{xs.max()} y={ys.min()}..{ys.max()}")

if __name__ == "__main__":
    a = load(sys.argv[1])
    describe(a)
    if len(sys.argv) > 2:
        b = load(sys.argv[2])
        print("--- second image ---")
        describe(b)
        print("--- comparison ---")
        compare(a, b)
