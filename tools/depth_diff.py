#!/usr/bin/env python3
"""depth_diff.py — compare the DEPTH buffers of two A/B arms of a GBI-free seam.

Why this exists
---------------
The colour capture (`tools/golden_capture.sh` vs docs/gbi-free/golden/) answers "does the frame look the same". It cannot answer
"which surface owns this pixel, and at what depth", and a residual that is a *depth/visibility*
defect therefore reads the same as a shading defect (iter 23/24 in PROGRESS.md burned iterations on
that ambiguity). `TUROK_CAPTURE_DEPTH=<path>` (gfx_egl.cpp) dumps the shared FBO's depth buffer as
raw float32 from the SAME frame as the colour PNG, for BOTH arms (Fast3D and the native path render
into one FBO), so this tool compares the two in true depth.

Interpretation
--------------
The port's projection is N64 guPerspective with near ~4 units, so the window depth d relates to the
view distance by  z = near / (1 - d)  (GL convention, d = (z_ndc+1)/2). We report
  * raw d deltas (bit-honest), and
  * view-distance deltas in world units (interpretable: "the native ground is 40 units further").
A pixel where one arm has written no geometry at all (d == 1.0 = the clear) is reported separately:
"coverage" is a different bug from "wrong depth" and conflating them is what made the residual look
unfathomable.

Usage:
  PYTHONPATH= tools/depth_diff.py --a ref.depth --b nat.depth [--near 4.0] [--block 40]
                                  [--region x0,y0,x1,y1] [--png out.prefix]
"""
import argparse
import struct
import sys

import numpy as np


def load(path):
    with open(path, "rb") as f:
        magic = f.read(4)
        if magic != b"TDPT":
            sys.exit(f"{path}: not a TDPT depth dump (magic={magic!r})")
        w, h = struct.unpack("<ii", f.read(8))
        buf = f.read(w * h * 4)
    d = np.frombuffer(buf, dtype="<f4").reshape(h, w)   # rows bottom-up (GL order)
    return d[::-1].copy()                               # flip to image (top-down) order


def dist(d, near):
    """window depth -> view distance in world units (d==1 -> infinite/cleared)."""
    with np.errstate(divide="ignore", invalid="ignore"):
        z = near / np.maximum(1e-9, 1.0 - d)
    z[d >= 1.0] = np.inf
    return z


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--a", required=True, help="reference depth dump (GBI / TUROK_NATIVE=0)")
    ap.add_argument("--b", required=True, help="test depth dump (native)")
    ap.add_argument("--near", type=float, default=4.0, help="projection near plane (port default 4)")
    ap.add_argument("--block", type=int, default=40)
    ap.add_argument("--region", default=None, help="x0,y0,x1,y1 (image coords) to restrict the report")
    ap.add_argument("--png", default=None, help="write <prefix>_a.png / _b.png / _d.png distance maps")
    args = ap.parse_args()

    a, b = load(args.a), load(args.b)
    if a.shape != b.shape:
        sys.exit(f"size mismatch: {a.shape} vs {b.shape}")
    h, w = a.shape
    za, zb = dist(a, args.near), dist(b, args.near)

    x0, y0, x1, y1 = 0, 0, w, h
    if args.region:
        x0, y0, x1, y1 = [int(v) for v in args.region.split(",")]
    sl = np.s_[y0:y1, x0:x1]

    ea = za[sl] >= 1e7          # arm A wrote nothing (clear)
    eb = zb[sl] >= 1e7
    both = ~ea & ~eb

    print(f"size {w}x{h}  region x{x0}..{x1} y{y0}..{y1}  near={args.near}")
    print(f"coverage:  A drew {100.0*(~ea).mean():5.1f}%   B drew {100.0*(~eb).mean():5.1f}%   "
          f"only A {(~ea & eb).mean()*100:5.1f}%   only B {(ea & ~eb).mean()*100:5.1f}%")
    if both.any():
        dz = zb[sl][both] - za[sl][both]
        adz = np.abs(dz)
        print(f"both-drawn ({both.mean()*100:.1f}%):  mean signed {dz.mean():+8.2f}u   "
              f"mean |dz| {adz.mean():8.2f}u   p95 {np.percentile(adz,95):8.2f}u   "
              f"max {adz.max():9.2f}u")
        dd = np.abs(b[sl][both] - a[sl][both])
        print(f"                        raw |dd| mean {dd.mean():.6f}  max {dd.max():.6f}")

    # block map of |dz| (and coverage-only blocks) — the "where" answer
    bs = args.block
    print(f"\nblock map ({bs}x{bs}), value = mean |dz| in world units "
          f"('--' = one arm empty, '=' = neither drew):")
    hdr = "      " + "".join(f"{x:>7}" for x in range(x0, x1, bs))
    print(hdr)
    for y in range(y0, y1, bs):
        row = f"y{y:4d} "
        for x in range(x0, x1, bs):
            sa = za[y:y+bs, x:x+bs]
            sb = zb[y:y+bs, x:x+bs]
            ma, mb = (sa >= 1e7).mean(), (sb >= 1e7).mean()
            if ma > 0.98 and mb > 0.98:
                row += f"{'=':>7}"
            elif ma > 0.98 or mb > 0.98:
                row += f"{'--':>7}"
            else:
                m = (~(sa >= 1e7)) & (~(sb >= 1e7))
                row += f"{np.abs(sb[m]-sa[m]).mean():7.1f}" if m.any() else f"{'?':>7}"
        print(row)

    if args.png:
        def save(path, z):
            v = np.clip(z, 0.0, 4000.0) / 4000.0
            g = (v * 255.0).astype(np.uint8)
            rgb = np.repeat(g[:, :, None], 3, axis=2)
            with open(path, "wb") as f:
                f.write(b"P6\n%d %d\n255\n" % (w, h))
                f.write(rgb.tobytes())
        save(args.png + "_a.png", za)
        save(args.png + "_b.png", zb)
        dzm = np.where((za < 1e7) & (zb < 1e7), np.abs(zb - za), 0.0)
        save(args.png + "_d.png", dzm * 4.0)
        print(f"\nwrote {args.png}_a.png / _b.png / _d.png (PPM, distance 0..4000u; _d is |dz|*4)")


if __name__ == "__main__":
    main()
