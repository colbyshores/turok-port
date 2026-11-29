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


def main(argv):
    args = [a for a in argv[1:]]
    metric, thresh, cells, as_json = 'max', 10, 0, False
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
    if as_json:
        import json
        print(json.dumps(out))
    else:
        print(f"{files[0]} (A)  vs  {files[1]} (B)   {w}x{h}")
        print(f"  mae        {mae:8.4f}      (mean |d| over 3 channels — the verdict number)")
        print(f"  bad_pct    {bad_pct:8.4f} %    (metric={metric} thresh={thresh})")
        print(f"  diff_pct   {diff_pct:8.4f} %    (any 1-bit change — diagnostic only)")
        print(f"  max_delta  {maxd:8d}")
        print(f"  identical  {'yes' if identical else 'no'}")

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
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
