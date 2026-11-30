#!/usr/bin/env python3
"""ppm_scale_split.py — decide the SHAPE of an A/B residual, not its size.

Why this file exists (iter 182): 3DS-6 has spent ~25 iterations ablating one *value*
lever at a time (combiner rule, chain selector, stage constant, prim/env register,
shade lane, fog lane, texedge, …) and one *sampling* lever at a time (mip range,
per-draw filter, half-texel uv bias, uv quantiser).  Both families are refuted by
measurement, yet `mae 6.0475` stands.  The reason every ablation could be inert while
the residual is not is that nobody ever asked what RELATIONSHIP the two arms' pixels
are in.  A lever test answers "is this axis the mechanism?" one axis at a time; this
tool answers "which of the three shapes is the residual?" once:

  POSITION    B ≈ A displaced.      Predicts: the fine band decorrelates, and a
                                    shift search REMOVES most of the mae.
  RESAMPLING  B ≈ A re-filtered.    Predicts: the fine band KEEPS correlating
                                    (a blur/LOD/filter/uv-phase change preserves the
                                    pattern), only its energy changes.
  CONTENT     B's fine band is a    Predicts: the fine band is uncorrelated AND no
              different image.      shift explains it — the pixels really are of
                                    different material, not the same material read
                                    differently.

All three are reachable on synthetic input (`--selftest` builds one pair per verdict
and asserts the tool names it), which is what makes a "CONTENT" verdict mean
something: the instrument is shown to be able to say the other two.

Usage:
  python3 tools/ppm_scale_split.py A.ppm B.ppm [--radius R] [--json]
  python3 tools/ppm_scale_split.py --selftest

Exit: 0 ok, 2 usage/IO, 3 selftest failure.
"""
import json
import sys

try:
    import numpy as np
except ImportError:  # pragma: no cover
    sys.stderr.write("ppm_scale_split: numpy is required\n")
    sys.exit(2)

# ---- thresholds (documented so a future iteration can argue with them) --------------
FINE_RADIUS = 3          # the box radius whose complement is "the fine band"; the
                         # render is 240x400, so r=3 is ~1.5 % of the short axis
COARSE_RADIUS = 8        # low pass whose remainder is "the coarse picture"
SHIFT_REACH = 4          # px, integer search: how far a displacement may hide
SHIFT_WINS = 0.50        # a shift must remove >50 % of the mae to be the mechanism
CORR_RESAMPLING = 0.50   # fine-band correlation at/above which the detail is the same


def read_ppm(path):
    with open(path, "rb") as f:
        data = f.read()
    if not data.startswith(b"P6"):
        raise ValueError("%s: not a binary PPM (P6)" % path)
    fields, pos = [], 2
    while len(fields) < 3:
        while pos < len(data) and data[pos:pos + 1].isspace():
            pos += 1
        if data[pos:pos + 1] == b"#":
            while pos < len(data) and data[pos:pos + 1] != b"\n":
                pos += 1
            continue
        start = pos
        while pos < len(data) and not data[pos:pos + 1].isspace():
            pos += 1
        fields.append(int(data[start:pos]))
    pos += 1
    w, h, maxv = fields
    if maxv != 255:
        raise ValueError("%s: only 8-bit PPM (maxval 255) is supported" % path)
    px = np.frombuffer(data[pos:pos + w * h * 3], dtype=np.uint8)
    if px.size != w * h * 3:
        raise ValueError("%s: truncated pixel data" % path)
    return px.reshape(h, w, 3).astype(np.float64)


def box(x, r):
    """Separable box mean of radius r, edge-clamped (no wrap: a frame edge is not a tile)."""
    k = np.ones(2 * r + 1, dtype=np.float64) / (2 * r + 1)
    y = np.pad(x, ((r, r), (0, 0)), mode="edge")
    out = np.zeros_like(x)
    for i, ki in enumerate(k):
        out += ki * y[i:i + x.shape[0], :]
    y = np.pad(out, ((0, 0), (r, r)), mode="edge")
    out = np.zeros_like(x)
    for i, ki in enumerate(k):
        out += ki * y[:, i:i + x.shape[1]]
    return out


def best_shift(a, b, reach=SHIFT_REACH, r=FINE_RADIUS):
    """Integer displacement of B relative to A that minimises the LOW-band mae (the low
    band only, so aliasing noise cannot win the search and so the "no shift" case is
    measured on the SAME quantity — comparing a low-band mae against a raw mae would
    report a pure blur as a 94 % shift win, which is the mistake this docstring exists
    to prevent). Returns (mae_best, mae_none, dx, dy)."""
    ca, cb = box(a, r), box(b, r)
    h, w = ca.shape
    m0 = float(np.abs(ca - cb).mean())
    best = (m0, m0, 0, 0)
    for dy in range(-reach, reach + 1):
        for dx in range(-reach, reach + 1):
            if dx == 0 and dy == 0:
                continue
            y0, y1 = max(0, dy), min(h, h + dy)
            x0, x1 = max(0, dx), min(w, w + dx)
            d = np.abs(ca[y0 - dy:y1 - dy, x0 - dx:x1 - dx] - cb[y0:y1, x0:x1]).mean()
            if d < best[0]:
                best = (float(d), m0, dx, dy)
    return best


def correlate(a, b):
    a = a - a.mean()
    b = b - b.mean()
    den = float(np.sqrt((a * a).sum() * (b * b).sum()))
    return float((a * b).sum() / den) if den > 0 else 0.0


def analyse(A, B):
    if A.shape != B.shape:
        raise ValueError("frames differ in size: %s vs %s" % (A.shape, B.shape))
    la, lb = A.mean(2), B.mean(2)
    out = {"w": A.shape[1], "h": A.shape[0], "raw_mae": float(np.abs(la - lb).mean())}

    # ---- coarse band: what survives heavy low-passing ---------------------------------
    ca, cb = box(la, COARSE_RADIUS), box(lb, COARSE_RADIUS)
    out["coarse_mae"] = float(np.abs(ca - cb).mean())
    va = float(((ca - ca.mean()) ** 2).mean())
    slope = float(((ca - ca.mean()) * (cb - cb.mean())).mean() / va) if va > 0 else 0.0
    resid = cb - (slope * (ca - ca.mean()) + cb.mean())
    vb = float(((cb - cb.mean()) ** 2).mean())
    out["coarse_slope"] = slope                      # B = slope*A + c : <1 = contrast loss
    out["coarse_r2"] = (1.0 - float((resid ** 2).mean()) / vb) if vb > 0 else 0.0
    out["coarse_mae_after_affine"] = float(np.abs(resid).mean())

    # ---- fine band: is the detail the SAME detail? -----------------------------------
    hp_a, hp_b = la - box(la, FINE_RADIUS), lb - box(lb, FINE_RADIUS)
    out["fine_sd_a"] = float(hp_a.std())
    out["fine_sd_b"] = float(hp_b.std())
    out["fine_ratio"] = (out["fine_sd_b"] / out["fine_sd_a"]) if out["fine_sd_a"] > 0 else 0.0
    out["fine_corr"] = correlate(hp_a, hp_b)
    # lag-1 autocorrelation per axis: a sampling difference leaves a smooth field, a
    # white one means the pixel-to-pixel detail is not a filtered image at all.
    def ac(x, axis):
        a, b = (x[:, :-1], x[:, 1:]) if axis == 1 else (x[:-1, :], x[1:, :])
        return correlate(a, b)
    out["fine_ac_x_a"], out["fine_ac_x_b"] = ac(hp_a, 1), ac(hp_b, 1)
    out["fine_ac_y_a"], out["fine_ac_y_b"] = ac(hp_a, 0), ac(hp_b, 0)

    # ---- whole-frame affine (the "mix toward a constant" family: fog/blend/overlay) ----
    per_ch = []
    for c in range(3):
        a, b = A[:, :, c].ravel(), B[:, :, c].ravel()
        am, bm = a.mean(), b.mean()
        va2 = float(((a - am) ** 2).mean())
        k = float(((a - am) * (b - bm)).mean() / va2) if va2 > 0 else 0.0
        r = b - (k * (a - am) + bm)
        vb2 = float(((b - bm) ** 2).mean())
        per_ch.append({"slope": k, "r2": (1.0 - float((r * r).mean()) / vb2) if vb2 > 0 else 0.0,
                       "mae_after": float(np.abs(r).mean())})
    out["channels"] = per_ch

    # ---- position test ---------------------------------------------------------------
    m, m0, dx, dy = best_shift(la, lb)
    out["shift"] = {"dx": dx, "dy": dy, "mae": m, "mae_none": m0,
                    "removed": (1.0 - m / m0) if m0 > 0 else 0.0}

    # ---- verdict ---------------------------------------------------------------------
    if out["shift"]["removed"] >= SHIFT_WINS:
        out["verdict"] = "POSITION"
    elif out["fine_corr"] >= CORR_RESAMPLING:
        out["verdict"] = "RESAMPLING"
    else:
        out["verdict"] = "CONTENT"
    return out


def report(r, a_path, b_path):
    S = sys.stdout
    S.write("ppm_scale_split: A=%s  B=%s  %dx%d\n" % (a_path, b_path, r["w"], r["h"]))
    S.write("  raw        mae %8.4f\n" % r["raw_mae"])
    S.write("  COARSE  r=%d mae %8.4f   slope %6.3f   r2 %5.3f   after-affine %8.4f\n"
            % (COARSE_RADIUS, r["coarse_mae"], r["coarse_slope"], r["coarse_r2"],
               r["coarse_mae_after_affine"]))
    S.write("  FINE    r=%d sd A %7.3f B %7.3f  ratio %5.3f  corr %6.3f   ac-x %5.2f/%5.2f  ac-y %5.2f/%5.2f\n"
            % (FINE_RADIUS, r["fine_sd_a"], r["fine_sd_b"], r["fine_ratio"], r["fine_corr"],
               r["fine_ac_x_a"], r["fine_ac_x_b"], r["fine_ac_y_a"], r["fine_ac_y_b"]))
    for i, c in enumerate(r["channels"]):
        S.write("  ch%d  B = %6.3f*A + c   r2 %5.3f   mae after %7.4f\n"
                % (i, c["slope"], c["r2"], c["mae_after"]))
    S.write("  SHIFT  low-band mae %8.4f -> %8.4f at (%+d,%+d)  removes %5.1f %%\n"
            % (r["shift"]["mae_none"], r["shift"]["mae"], r["shift"]["dx"], r["shift"]["dy"],
               100.0 * r["shift"]["removed"]))
    S.write("VERDICT: %s\n" % r["verdict"])


def selftest():
    """Build one synthetic pair per verdict and assert the tool names each one."""
    rng = np.random.default_rng(20261203)
    h, w = 120, 80
    base = box(rng.normal(0, 1, (h, w)), 4)
    base = (base / base.std()) * 26.0 + 90.0                     # a smooth scene ~90
    w = w
    # Detail with a ~2 px correlation length: real texture detail, and — the reason the
    # first cut of this selftest FAILED — the only kind of detail for which "the same
    # detail, filtered differently" can still correlate.  White noise blurred again is a
    # different image by construction, so it cannot serve as the RESAMPLING control.
    d1 = box(rng.normal(0, 1, (h, w)), 1)
    detail = (d1 / d1.std()) * 22.0
    A = np.clip(base + detail, 0, 255)
    A = np.repeat(A[:, :, None], 3, axis=2)

    # POSITION: a genuine displacement of the same image
    pos = np.roll(np.roll(A, 3, axis=0), 2, axis=1)
    # RESAMPLING: the same detail, low-passed (a filter/LOD change)
    res = np.repeat(box(A[:, :, 0], 1)[:, :, None], 3, axis=2)
    # CONTENT: the coarse picture is preserved, the fine band is replaced by different detail
    d2 = box(np.random.default_rng(7).normal(0, 1, (h, w)), 1)
    con = np.clip(base + (d2 / d2.std()) * 22.0, 0, 255)          # same spectrum, other content
    con = np.repeat(con[:, :, None], 3, axis=2)

    fails = 0
    for name, B, want in (("POSITION", pos, "POSITION"),
                          ("RESAMPLING", res, "RESAMPLING"),
                          ("CONTENT", con, "CONTENT")):
        r = analyse(A, B)
        ok = r["verdict"] == want
        fails += 0 if ok else 1
        sys.stdout.write("  selftest %-10s -> %-10s (fine_corr %5.3f, shift removes %5.1f %%) %s\n"
                         % (name, r["verdict"], r["fine_corr"],
                            100.0 * r["shift"]["removed"], "ok" if ok else "FAIL"))
    sys.stdout.write("selftest: %s\n" % ("PASS" if fails == 0 else "FAIL (%d)" % fails))
    return 0 if fails == 0 else 3


def main(argv):
    if len(argv) >= 2 and argv[1] == "--selftest":
        return selftest()
    args = [a for a in argv[1:] if not a.startswith("--")]
    flags = [a for a in argv[1:] if a.startswith("--")]
    if len(args) != 2:
        sys.stderr.write(__doc__)
        return 2
    try:
        A, B = read_ppm(args[0]), read_ppm(args[1])
    except (IOError, OSError, ValueError) as e:
        sys.stderr.write("ppm_scale_split: %s\n" % e)
        return 2
    r = analyse(A, B)
    if "--json" in flags:
        sys.stdout.write(json.dumps(r, indent=2, sort_keys=True) + "\n")
    else:
        report(r, args[0], args[1])
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
