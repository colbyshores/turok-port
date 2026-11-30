#!/usr/bin/env python3
"""ppm_hfprobe.py — split one A/B pair by WHO DREW THE PIXELS, using high-frequency energy.

WHY THIS FILE EXISTS. Every 3DS-6 attribution so far compared two arms over the WHOLE frame, so
every number it produced mixed two populations: pixels the native path drew (the population under
investigation) and pixels the reference still drew in BOTH arms, because the A/B mask leaves some
seams un-migrated (`native s1,s2,s3,s4,s5,s7` leaves S8 HUD 2D, S9 automap, S10 title, S11 sun,
S12 screen effects on the interpreter). Those pixels are expected to be BIT-IDENTICAL, and they
are — which makes them a WITHIN-FRAME CONTROL for free: a statistic that separates the two
populations on the same frame, same scene, same camera, same upload of the same cartridge bytes
cannot be explained by anything scene-side.

The statistic is LOCAL HIGH-PASS ENERGY, `hp = luma - gaussian(luma, sigma)`, and the quantity is
the per-cell ratio `std(hp_B)/std(hp_A)`. A value/combiner/constant difference (the hypothesis
family 3DS-6 spent iters 156-179 refuting one member at a time) multiplies or offsets the SAME
detail pattern, so it leaves this ratio at 1 while moving `mae`. A SAMPLING difference (filter,
lod, texcoord scale, uv collapse) attenuates the detail itself, so it moves this ratio and leaves
the cell's mean roughly alone.

  tools/ppm_hfprobe.py A.ppm B.ppm              # populations + cell grid
  tools/ppm_hfprobe.py A.ppm B.ppm --cells 8 --sigma 1.5

`--identity T` sets the |d luma| at or below which a cell counts as reference-owned (default 0,
i.e. only bit-identical cells). Cells are the unit because the mask boundary is a DRAW boundary,
not a pixel mask: a triangle edge can straddle it, so a cell is classified only when ALL of its
pixels agree.
"""
import sys
import argparse
import numpy as np


def read_ppm(path):
    with open(path, "rb") as f:
        data = f.read()
    if not data.startswith(b"P6"):
        raise SystemExit(f"{path}: not a P6 PPM")
    fields, pos = [], 2
    while len(fields) < 3:
        while pos < len(data) and data[pos : pos + 1].isspace():
            pos += 1
        if data[pos : pos + 1] == b"#":
            while data[pos : pos + 1] not in (b"\n", b""):
                pos += 1
            continue
        start = pos
        while pos < len(data) and not data[pos : pos + 1].isspace():
            pos += 1
        fields.append(int(data[start:pos]))
    pos += 1
    w, h, _ = fields
    return np.frombuffer(data[pos : pos + w * h * 3], dtype=np.uint8).reshape(h, w, 3).astype(np.float64)


def highpass(luma, sigma):
    """luma - gaussian(luma, sigma), separable and normalised at the borders."""
    k = int(max(1, round(3.0 * sigma)))
    x = np.arange(-k, k + 1, dtype=np.float64)
    g = np.exp(-(x * x) / (2.0 * sigma * sigma))
    g /= g.sum()
    h, w = luma.shape
    pad = np.pad(luma, k, mode="edge")
    tmp = np.zeros((h + 2 * k, w))
    for i, gi in enumerate(g):
        tmp += gi * pad[:, i : i + w]
    out = np.zeros((h, w))
    for i, gi in enumerate(g):
        out += gi * tmp[i : i + h, :]
    return luma - out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("a")
    ap.add_argument("b")
    ap.add_argument("--cells", type=int, default=20, help="cell edge in pixels (default 20)")
    ap.add_argument("--sigma", type=float, default=1.5, help="high-pass gaussian sigma (default 1.5)")
    ap.add_argument("--identity", type=float, default=0.0, help="|d luma| <= T counts as reference-owned")
    a = ap.parse_args()
    A = read_ppm(a.a)
    B = read_ppm(a.b)
    if A.shape != B.shape:
        raise SystemExit(f"size mismatch {A.shape} vs {B.shape}")
    la = A.mean(axis=2)
    lb = B.mean(axis=2)
    d = np.abs(la - lb)
    hpa = highpass(la, a.sigma)
    hpb = highpass(lb, a.sigma)
    H, W = la.shape
    c = a.cells
    rows, cols = H // c, W // c

    print(f"{a.a} (A)  vs  {a.b} (B)   {W}x{H}   cells {c}px  sigma {a.sigma}")
    print(f"  whole frame: mae {np.abs(A - B).mean():.4f}  luma-hp ratio {hpb.std() / max(hpa.std(), 1e-9):.3f}")
    print(f"  hp std: A {hpa.std():.3f}  B {hpb.std():.3f}")

    idset, natset, mixed = [], [], []
    grid = []
    for r in range(rows):
        line = []
        for q in range(cols):
            y0, x0 = r * c, q * c
            ca = hpa[y0 : y0 + c, x0 : x0 + c].std()
            cb = hpb[y0 : y0 + c, x0 : x0 + c].std()
            cd = d[y0 : y0 + c, x0 : x0 + c].max()
            ratio = cb / ca if ca > 0.30 else float("nan")
            line.append(ratio)
            if cd <= a.identity:
                idset.append((ca, cb, cd))
            elif cd > 2.0:
                natset.append((ca, cb, cd))
            else:
                mixed.append((ca, cb, cd))
        grid.append(line)

    def report(name, ss):
        if not ss:
            print(f"  {name:<22} (no cells)")
            return
        a_ = np.array(ss)
        lowdetail = a_[:, 0] <= 0.30
        det = a_[~lowdetail]
        print(
            f"  {name:<22} cells {len(ss):4d}  mae {a_[:, 2].mean():7.4f}  "
            f"hp A {a_[:, 0].mean():6.3f} B {a_[:, 1].mean():6.3f}"
            + (f"  ratio {det[:, 1].mean() / max(det[:, 0].mean(), 1e-9):6.3f}"
               f"  ({len(det)} detail cells)" if len(det) else "  (no detail cells)")
        )

    report("reference-owned", idset)
    report("native-owned", natset)
    report("ambiguous", mixed)

    print("  cell ratio grid (columns = x, ' . ' = reference-owned, ' x ' = no detail in A):")
    for r in range(rows):
        out = ""
        for q in range(cols):
            y0, x0 = r * c, q * c
            cd = d[y0 : y0 + c, x0 : x0 + c].max()
            v = grid[r][q]
            if cd <= a.identity:
                out += " . "
            elif v != v:
                out += " x "
            else:
                out += "%3d" % min(999, int(round(v * 100)))
        print(f"    {r * c:4d} {out}")


if __name__ == "__main__":
    main()
