#!/usr/bin/env python3
"""ppm_ab.py — A/B two P6 PPM captures with ONE named definition per metric.

WHY THIS FILE EXISTS: three consecutive 3DS-6 iterations (129, 130, 132) reported a `bad_pct`
that could not be reproduced from the same artifacts, because each was an ad-hoc script that did
not survive into the tree. A metric whose definition is not in the repo is not a measurement, it
is a memory. So the definition lives here, and every number a finding quotes names the switch it
came from.

  --metric max   (DEFAULT) a pixel is BAD if max(|dr|,|dg|,|db|) > --thresh   [PPM_AB_BAD=max]
  --metric mean            a pixel is BAD if mean(|dr|,|dg|,|db|) > --thresh  [PPM_AB_BAD=mean]
  --metric sum             a pixel is BAD if |dr|+|dg|+|db| > --thresh       [PPM_AB_BAD=sum]
  --metric all             a pixel is BAD if all three channels exceed --thresh (strictest)

`mae` is the mean absolute error over all three channels (the number every 3DS-6 verdict has
actually rested on: it reproduces to two decimals across boots). `diff_pct` (any 1-bit change) is
provided for continuity only — it counts a pixel on a ±1 rounding difference and was retired as a
verdict metric in iters 58/60; never gate on it.

`--cells N` prints a signed N-px cell grid of (B - A) mean luminance, which is what turned 3DS-6's
"border-shaped residual" into "one directional band, +5..+10" in iter 132.

`--by-luma` conditions the residual on the REFERENCE's own luminance: for each 25-level bucket of A's
luma it prints n, the mean signed residual (B - A) and each arm's luma sd. This exists because it
separates the two mechanisms a per-region table cannot: a per-draw ADDITIVE constant is luma-blind
(flat residual across every bucket), while a blend/lerp toward a constant -- fog, a combiner stage
constant, any `(1-f)*A + f*C` -- produces a residual that is a decreasing function of the pixel's own
value, i.e. a contrast loss that is INVISIBLE in flat regions. Iter 139 used it to retract "the
residual is a per-region photometric lift" (see
findings/3ds6-the-residual-is-a-contrast-loss-not-an-additive-lift.md): the flat sky band that
iter 137 measured as "sd unchanged, mean lifted" is bit-identical here, and the whole frame's luma sd
falls 14.6 -> 12.9, which is the same fact seen where there is contrast to lose.

  tools/ppm_ab.py /tmp/iter130_A.ppm /tmp/iter130_B.ppm --by-luma
  tools/ppm_ab.py A.ppm B.ppm --by-luma --region 0,201,400,240

`--region X0,Y0,X1,Y1` (repeatable, half-open `[x0,x1) x [y0,y1)` in CAPTURE pixel coords) reports,
per region and per arm, mean RGB, luma standard deviation, exact-equal fraction and in-region `mae`.
This exists because iter 137's decisive fact -- "the near band's sd is unchanged (14.5 -> 14.4) while
its mean is lifted +6/+4.5/+6.2, and the interior is 68-71 % bit-identical" -- was produced by
hand-written PIL one-liners that did not survive into the tree, so the finding's numbers could not be
re-derived by the next reader. Reproduce them with:

  tools/ppm_ab.py /tmp/iter130_A.ppm /tmp/iter130_B.ppm \
      --region 0,0,48,120 --region 0,340,48,400 --region 100,100,180,300

WHY mean/sd/exact-equal and not a fit: a least-squares slope/intercept over a narrow-range region is
ill-conditioned (see findings/3ds6-the-residual-is-a-coherent-lift-and-the-near-leg-is-now-consumed.md
§1). "unchanged sd + lifted mean" is the robust discriminator between an additive term and a
resampling/geometry difference, and it is what these columns exist to show.

Usage:
  tools/ppm_ab.py A.ppm B.ppm [--metric max] [--thresh 10] [--cells 40] [--json]
Exit: 0 = measured (always, unless an input is unreadable).
"""
import sys


def read_ppm(path):
    with open(path, 'rb') as f:
        data = f.read()
    if data[:2] != b'P6':
        raise SystemExit(f"{path}: not a P6 PPM")
    # header: P6 <w> <h> <maxval>\n  (comments allowed)
    i, fields = 2, []
    while len(fields) < 3:
        while i < len(data) and data[i:i + 1].isspace():
            i += 1
        if data[i:i + 1] == b'#':
            while i < len(data) and data[i:i + 1] != b'\n':
                i += 1
            continue
        j = i
        while j < len(data) and not data[j:j + 1].isspace():
            j += 1
        fields.append(int(data[i:j]))
        i = j
    w, h, maxv = fields
    if maxv > 255:
        raise SystemExit(f"{path}: only 8-bit PPM is supported (maxval {maxv})")
    while i < len(data) and data[i:i + 1].isspace():
        i += 1
    px = data[i:i + w * h * 3]
    if len(px) < w * h * 3:
        raise SystemExit(f"{path}: truncated pixel data")
    return w, h, px


def parse_region(s):
    parts = s.split(',')
    if len(parts) != 4:
        raise SystemExit(f"--region wants X0,Y0,X1,Y1 (got {s!r})")
    x0, y0, x1, y1 = (int(p) for p in parts)
    if x1 <= x0 or y1 <= y0:
        raise SystemExit(f"--region {s}: empty (needs x1>x0 and y1>y0)")
    return x0, y0, x1, y1


def region_stats(w, h, pa, pb, reg):
    """Per-arm mean RGB + luma sd, exact-equal fraction and mae over one half-open rect."""
    x0, y0, x1, y1 = reg
    x0, y0 = max(0, x0), max(0, y0)
    x1, y1 = min(w, x1), min(h, y1)
    n = max(0, (x1 - x0) * (y1 - y0))
    if n == 0:
        return None
    sir = sig = sib = 0
    sbr = sbg = sbb = 0
    sla = slb = 0.0
    sqa = sqb = 0.0
    dsum = 0
    eq = 0
    for y in range(y0, y1):
        base = y * w
        for x in range(x0, x1):
            o = (base + x) * 3
            ar, ag, ab = pa[o], pa[o + 1], pa[o + 2]
            br, bg, bb = pb[o], pb[o + 1], pb[o + 2]
            sir += ar; sig += ag; sib += ab
            sbr += br; sbg += bg; sbb += bb
            la = (ar + ag + ab) / 3.0
            lb = (br + bg + bb) / 3.0
            sla += la; sqa += la * la
            slb += lb; sqb += lb * lb
            dsum += abs(ar - br) + abs(ag - bg) + abs(ab - bb)
            eq += 1 if (ar == br and ag == bg and ab == bb) else 0
    def sd(s, sq):
        m = s / n
        v = sq / n - m * m
        return (v ** 0.5) if v > 0 else 0.0
    return {
        'n': n,
        'a_mean': (sir / n, sig / n, sib / n), 'b_mean': (sbr / n, sbg / n, sbb / n),
        'a_sd': sd(sla, sqa), 'b_sd': sd(slb, sqb),
        'mae': dsum / (3.0 * n), 'eq_pct': 100.0 * eq / n,
    }


LUMA_BUCKETS = [(0, 25), (25, 50), (50, 75), (75, 100), (100, 125), (125, 256)]


def by_luma_stats(w, h, pa, pb, reg):
    """Residual conditioned on the REFERENCE's (A's) luma: one row per 25-level bucket.

    The discriminator this exists for: an ADDITIVE per-draw constant gives the same mean residual in
    every bucket (it does not know the pixel's value); a blend toward a constant gives a residual that
    falls as the pixel brightens (and vanishes where the pixel sits at the constant). `sd A/B` per
    bucket is what makes the second visible as a CONTRAST loss rather than a shift.
    """
    x0, y0, x1, y1 = reg
    x0, y0 = max(0, x0), max(0, y0)
    x1, y1 = min(w, x1), min(h, y1)
    acc = [{'n': 0, 'sa': 0.0, 'sb': 0.0, 'sd': 0.0, 'sdd': 0.0} for _ in LUMA_BUCKETS]
    for y in range(y0, y1):
        base = y * w
        for x in range(x0, x1):
            o = (base + x) * 3
            la = (pa[o] + pa[o + 1] + pa[o + 2]) / 3.0
            lb = (pb[o] + pb[o + 1] + pb[o + 2]) / 3.0
            for i, (lo, hi) in enumerate(LUMA_BUCKETS):
                if lo <= la < hi:
                    a = acc[i]
                    d = lb - la
                    a['n'] += 1
                    a['sa'] += la
                    a['sb'] += lb
                    a['sd'] += d
                    a['sdd'] += d * d
                    break
    def sd(s, sq, n):
        m = s / n
        v = sq / n - m * m
        return (v ** 0.5) if v > 0 else 0.0
    rows = []
    for (lo, hi), a in zip(LUMA_BUCKETS, acc):
        if a['n'] == 0:
            continue
        rows.append({'bucket': f'{lo}-{hi - 1 if hi < 256 else "+"}', 'n': a['n'],
                     'a_mean': a['sa'] / a['n'], 'b_mean': a['sb'] / a['n'],
                     'resid': a['sd'] / a['n'],
                     'resid_sd': sd(a['sd'], a['sdd'], a['n'])})
    return rows


def main(argv):
    args = [a for a in argv[1:]]
    metric, thresh, cells, as_json = 'max', 10, 0, False
    by_luma = False
    regions = []
    files = []
    k = 0
    while k < len(args):
        a = args[k]
        if a == '--metric':
            k += 1; metric = args[k]
        elif a == '--thresh':
            k += 1; thresh = int(args[k])
        elif a == '--cells':
            k += 1; cells = int(args[k])
        elif a == '--region':
            k += 1; regions.append(parse_region(args[k]))
        elif a == '--by-luma':
            by_luma = True
        elif a == '--json':
            as_json = True
        elif a in ('-h', '--help'):
            print(__doc__); return 0
        else:
            files.append(a)
        k += 1
    if len(files) != 2:
        print(__doc__); return 2
    if metric not in ('max', 'mean', 'sum', 'all'):
        raise SystemExit(f"unknown --metric {metric}")

    wa, ha, pa = read_ppm(files[0])
    wb, hb, pb = read_ppm(files[1])
    if (wa, ha) != (wb, hb):
        raise SystemExit(f"size mismatch: {wa}x{ha} vs {wb}x{hb}")
    w, h, n = wa, ha, wa * ha

    total = 0
    bad = 0
    changed = 0
    maxd = 0
    for p in range(n):
        o = p * 3
        dr = pa[o] - pb[o]
        dg = pa[o + 1] - pb[o + 1]
        db = pa[o + 2] - pb[o + 2]
        ar, ag, ab = abs(dr), abs(dg), abs(db)
        total += ar + ag + ab
        m = max(ar, ag, ab)
        if m > maxd:
            maxd = m
        if m:
            changed += 1
        if metric == 'max':
            isbad = m > thresh
        elif metric == 'mean':
            isbad = (ar + ag + ab) / 3.0 > thresh
        elif metric == 'sum':
            isbad = (ar + ag + ab) > thresh
        else:
            isbad = ar > thresh and ag > thresh and ab > thresh
        if isbad:
            bad += 1

    mae = total / (3.0 * n)
    bad_pct = 100.0 * bad / n
    diff_pct = 100.0 * changed / n

    # pixel-identical check must not depend on float formatting
    identical = (pa == pb)

    out = {
        'a': files[0], 'b': files[1], 'w': w, 'h': h,
        'mae': round(mae, 4), 'bad_pct': round(bad_pct, 4),
        'diff_pct': round(diff_pct, 4), 'max_delta': maxd,
        'bad_metric': metric, 'bad_thresh': thresh, 'identical': identical,
    }
    # `--json` prints ONE object at the very end (so `--json --region` stays parseable); the text
    # branch prints the header here and the region table below it.
    if not as_json:
        print(f"{files[0]} (A)  vs  {files[1]} (B)   {w}x{h}")
        print(f"  mae        {mae:8.4f}      (mean |d| over 3 channels — the verdict number)")
        print(f"  bad_pct    {bad_pct:8.4f} %    (metric={metric} thresh={thresh})")
        print(f"  diff_pct   {diff_pct:8.4f} %    (any 1-bit change — diagnostic only)")
        print(f"  max_delta  {maxd:8d}")
        print(f"  identical  {'yes' if identical else 'no'}")

    reg_out = []
    if regions:
        # The per-region table iter 137 used, so its numbers are reproducible from the tree.
        if not as_json:
            print(f"  regions ({len(regions)}), half-open [x0,x1) x [y0,y1), capture pixels:")
            print(f"    {'rect':>16} {'n':>7}  {'A mean RGB':>17} {'B mean RGB':>17} "
                  f"{'sd A/B':>13} {'eq%':>6} {'mae':>7}")
        for reg in regions:
            st = region_stats(w, h, pa, pb, reg)
            if st is None:
                print(f"    {str(reg):>16}  (outside the frame)")
                continue
            am, bm = st['a_mean'], st['b_mean']
            if not as_json:
                print(f"    {str(reg):>16} {st['n']:>7}  "
                  f"{am[0]:6.1f}/{am[1]:5.1f}/{am[2]:5.1f} {bm[0]:6.1f}/{bm[1]:5.1f}/{bm[2]:5.1f} "
                  f"{st['a_sd']:6.1f}/{st['b_sd']:5.1f} {st['eq_pct']:6.1f} {st['mae']:7.2f}")
            reg_out.append({'rect': list(reg), 'n': st['n'],
                            'a_mean': [round(v, 2) for v in am],
                            'b_mean': [round(v, 2) for v in bm],
                            'a_sd': round(st['a_sd'], 2), 'b_sd': round(st['b_sd'], 2),
                            'eq_pct': round(st['eq_pct'], 2), 'mae': round(st['mae'], 4)})
    luma_out = []
    if by_luma:
        # Residual conditioned on A's own luma: the additive-vs-blend discriminator (see module docstring).
        rects = regions if regions else [(0, 0, w, h)]
        for reg in rects:
            rows = by_luma_stats(w, h, pa, pb, reg)
            if not rows:
                continue
            if not as_json:
                st = region_stats(w, h, pa, pb, reg)
                print(f"  by-luma over {str(reg)} (bucket = A's mean-channel luma)" +
                      (f"; region luma sd A/B = {st['a_sd']:.2f}/{st['b_sd']:.2f}" if st else "") + ":")
                print(f"    {'A luma':>8} {'n':>7} {'A mean':>8} {'B mean':>8} "
                      f"{'resid B-A':>10} {'resid sd':>9}")
                for r in rows:
                    print(f"    {r['bucket']:>8} {r['n']:>7} {r['a_mean']:8.2f} {r['b_mean']:8.2f} "
                          f"{r['resid']:+10.2f} {r['resid_sd']:9.2f}")
            luma_out.append({'rect': list(reg), 'rows': [
                {k: (round(v, 2) if isinstance(v, float) else v) for k, v in r.items()} for r in rows]})

    if cells:
        # signed cell grid, mean (B - A) of per-pixel mean luminance
        cw = max(1, w // cells)
        ch = max(1, h // cells)
        print(f"  signed cells (B-A) mean luma, {cw}x{ch} px:")
        for cy in range(0, h, ch):
            row = []
            for cx in range(0, w, cw):
                s = c = 0
                for y in range(cy, min(cy + ch, h)):
                    base = y * w
                    for x in range(cx, min(cx + cw, w)):
                        o = (base + x) * 3
                        la = (pa[o] + pa[o + 1] + pa[o + 2]) / 3.0
                        lb = (pb[o] + pb[o + 1] + pb[o + 2]) / 3.0
                        s += lb - la
                        c += 1
                row.append(f"{s / c:+6.1f}")
            print('    ' + ' '.join(row))

    if as_json:
        import json
        if reg_out:
            out['regions'] = reg_out
        if luma_out:
            out['by_luma'] = luma_out
        print(json.dumps(out))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
