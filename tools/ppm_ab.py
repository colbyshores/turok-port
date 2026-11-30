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

`--by-grad` conditions the residual on the REFERENCE's own LOCAL GRADIENT (max |d luma| over the 4
neighbours): per bucket it prints n, the mean gradient, each arm's luma sd within the bucket, their
ratio `sdB/sdA` and the mean signed residual. This separates the two mechanisms `--by-luma` cannot:
a FILTER/SAMPLING difference loses energy only where the reference has high-frequency content, so
`sdB/sdA` falls with gradient; a uniform compression of the AC component (a blend toward a constant)
shows the same absolute residual growth but a FLAT ratio. Iter 144 used it to retire the
"mip chain / sampling filter" family for the 3DS-6 viewmodel band:
findings/3ds6-the-mip-chain-is-not-the-bands-owner-and-the-ac-deficit-is-flat.md.

  tools/ppm_ab.py /tmp/iter130_A.ppm /tmp/iter144_mip1.ppm --region 0,280,400,344 --by-grad

`--by-cond C.ppm` conditions the residual on a THIRD ARM's own per-pixel contribution, measured as the
abs luma difference |B - C|. This is the ABLATION axis: C is the same native arm with one term removed
(`nativefog 0` for the fog stage), so |B - C| is that term's own share of each pixel, and the question it
answers is *which population carries the residual* -- the one where the term acts, or the one where it
is ~0. Neither `--by-luma` nor `--by-grad` can answer it: both condition on the REFERENCE image, which
knows nothing about which draws the native arm actually ran. Iter 162 raised it as the check on its own
"the residual is depth/fog weighted" reading; the collapse-to-zero test is stated in its §6.

  tools/ppm_ab.py /tmp/iter161_A.ppm /tmp/iter161_B.ppm --by-cond /tmp/iter162_fog0.ppm

`--cond-max N C.ppm` is the mirror of `--by-cond`: instead of bucketing by the ablated term's share
`|B - C|` (same definition, mean-channel luma), it DROPS every pixel whose share exceeds `N` and scores the
rest. That turns every other switch (`--shift`, `--by-grad`, `--region`, `--partition`, the frame verdict)
into a SCOPED measurement over the population the ablated term does not reach. Iter 165 §5 named it: the
bottom band's untouched 62 % (share 0, `mae 8.38`, signed -0.20, `sdB/sdA 0.978`) is a fetch/UV shape that
iters 144/151 had only ever been retired FRAME-WIDE -- and a family retired at one scale has to be re-opened
at the scale where it is claimed, never re-used as a blanket exoneration.

  tools/ppm_ab.py /tmp/iter161_A.ppm /tmp/iter161_B.ppm --cond-max 1 /tmp/iter162_fog0.ppm \
      --region 0,280,240,400 --shift 4 --by-grad

`--sweep-scale C.ppm` and `--project C.ppm` are the two ways to USE `--by-cond`. Both take C = the same
arm with one term ablated, and both exist because of the same fact: when the ablated term is a TERMINAL
lerp stage (the fog stage is `out = T*(1-f) + F*f`, and C is that stage removed, i.e. `T`), then the arm at
factor-scale `s` is exactly

    B(s) = B + (s-1) * (B - C)

so a whole family of arms can be PREDICTED from two existing captures. `--sweep-scale` prints `mae` and
`bad_pct` per `s` and marks the optimum, i.e. it says whether a boot on the lever can pay for itself at all.
It is validated on a real device arm: predicting `nativefogscale 85` from B and C reproduces the captured
arm to per-pixel `mae` 0.30 against an ablation effect of 1.46 (iter 163).

  tools/ppm_ab.py /tmp/iter161_A.ppm /tmp/iter161_B.ppm --sweep-scale /tmp/iter162_fog0.ppm

`--project` asks the second question: how much of the residual is ALIGNED with the ablated term's direction
`B - C`, per pixel? It fits one free `k` per pixel and reports the L1 reduction -- and because a free
parameter on a 3-channel budget is nearly free, it ALWAYS prints two NULL arms beside the real one (the same
fit with the direction taken from a different pixel). Iter 163 measured real 79.7 % against null 75.6 %:
the projection is an overfit trap unless the null is printed beside it, so the null cannot be omitted. Read
the DIFFERENCE, never the headline number.

  tools/ppm_ab.py A.ppm B.ppm --project C.ppm

`--partition` appends the FOUR NAMED REGIONS every 3DS-6 residual claim is stated in, as fractions of
the frame so they land on a 240x400 capture exactly where the prose rects did (`stripe 0,40,96,280`,
`interior 96,40,240,280`, `top band 0,0,240,40`, `bottom band 0,280,240,400`). They are fractions, not
pixels, because iters 134-161 quoted those four rects in prose and hand-typed them into `--region` on
every measurement; a partition that lives in one call cannot drift between iterations (the same reason
`bad_pct` moved into this file in iter 133), and one command can now replace a four-flag line:

  tools/ppm_ab.py /tmp/iter161_A.ppm /tmp/iter161_B.ppm --partition

`--shift R` scores A against B sampled at `(x+dx, y+dy)` for every `dx,dy` in `[-R,R]` and prints the
identity's `mae`, the best offset and the gain. The identity being the global MINIMUM is the cheap
proof that the residual is a per-pixel VALUE difference and not an image-space displacement (viewport,
stitch, subpixel) -- run it before spending a boot on any geometric hypothesis. Iter 144 used it to
retire that family for the 3DS-6 band and for the frame interior:
findings/3ds6-the-mip-chain-is-not-the-bands-owner-and-the-residual-is-a-value-difference.md

  tools/ppm_ab.py /tmp/iter130_A.ppm /tmp/iter143_sp0.ppm --region 0,280,44,320 --shift 4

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
`--owner MAP.pgm [--owner-log boot.log]` turns the 3DS-6 owner lattice (`sdmc:/3ds/turok/ownermap.pgm`,
written by `c3d_owner_dump` in port/src/tgfx_c3d.c) into a PER-MATERIAL residual table: each lattice probe
names the draw whose triangle wins the depth test at that pixel, and a small window around the probe is
scored. This is the switch that replaces "one hypothesis per boot" with "every draw on one line, ranked".
`--owner-window N` sets the half-size (default 2 = 5x5).

  tools/ppm_ab.py /tmp/iter130_A.ppm /tmp/iter146_A.ppm --owner /tmp/ownermap.pgm --owner-log boot.log

`--patch-log FILE` joins the 3DS-6 PROBE LATTICE (`[tgfx3ds] patchp ...` lines, written by
`c3d_census_report` in port/src/tgfx_c3d.c) to both captures. Each line names a probe pixel, the draw
whose triangle covers it (nearest z first), and the CPU model's prediction `pred` of the pixel that draw
should write. Reading A and B at that pixel gives the split the residual has needed since iter 158 §3:
|pred-B| << |pred-A| means the model reproduces the NATIVE arm (so the deficit is in the model's inputs —
texel/uv/shade), while |pred-A| << |pred-B| means the model reproduces the REFERENCE (so the GPU is not
executing that model there — state/TEV/blend, a backend bug). Probes whose reference luma is >= 120 are
summarised separately, because the band's highlight population is the open one.

  tools/ppm_ab.py A.ppm B.ppm --patch-log boot.log

`--owner-loser OWNLOSER.pgm` (needs `--owner`) reads the SECOND-nearest cover lattice
(`ownloser.pgm`, written beside `ownermap.pgm`) and splits each winner material's cells into
`same` (no other material stacked behind — a single surface) vs `over` (a different material just
behind the winner), reporting each group's probe count and `mae` plus a histogram of the covering
losers. That is the iter-154 §4 probe: a large residual living only in the `over` group means the
cell's difference is a different SET OF COVERING DRAWS (overdraw/order), not the material's shading.

  tools/ppm_ab.py A.ppm B.ppm --owner ownermap.pgm --owner-loser ownloser.pgm --owner-log boot.log

`--owner-rect X0,Y0,X1,Y1` and `--owner-cond C.ppm --owner-share N` SCOPE any `--owner*` analysis before it
accumulates: `--owner-rect` keeps only lattice cells whose capture-space CENTRE is inside the rect, and
`--owner-share` keeps only cells whose centre's `|B - C|` mean-channel luma (the same definition `--by-cond`
buckets) clears `N`. The two compose, which is what lets one run ask *are the heavy-fog cells at the frame's
vertical extremes owned by the same materials as the interior's?* -- same fog-share band, different screen
position -- instead of only "which material owns the whole frame". Iter 164 used this to split the twin
bands: the bottom band's owners were different draws AND a pure ~1.54x fog-AMOUNT deficit, while the top
band turned out to be a different (non-fog) mechanism the aggregate table had hidden.

  tools/ppm_ab.py A.ppm B.ppm --owner ownermap.pgm --owner-cond fog0.ppm --owner-share 16 \
      --owner-log boot.log --owner-rect 0,280,240,400

`--scanline Y,X0,X1` prints a 1-PIXEL horizontal slice: per-x luma for both arms, the signed
`B-A`, and the best 1-D integer shift (identity-is-the-minimum, same test as `--shift` but
restricted to x). This exists because a probe LATTICE aliases against a feature smaller than its
spacing: iter 159's 6x4 lattice (8x12 px) inferred a "16.7 px displaced peak" from a 5x5 box mean
whose own adjacent-probe residuals alternated +1.0/-36.0/-12.0 (a plane fit gave R^2=0.254). A
1-px row is the sample interval the effect size asks for, and it settled the question in one
offline read of the EXISTING pair (zero boots): the best 1-D dx is +0, so B is not A shifted —
it is a different profile at the same place. See
findings/3ds6-the-scanline-refutes-the-displacement-and-the-error-mass-is-the-world.md.

  tools/ppm_ab.py /tmp/iter130_A.ppm /tmp/iter130_B.ppm --scanline 303,0,48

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


def region_stats(w, h, pa, pb, reg, metric='max', thresh=10, mask=None):
    """Per-arm mean RGB + luma sd, exact-equal fraction, mae, bad_pct and max_delta.

    `bad_pct`/`max_delta` use the SAME definition as the frame-level verdict (`--metric`/`--thresh`,
    default max>10) so a per-region table can be compared to the frame number without a second rule.
    Iter 160 added them: ranking residual regions by `mae` alone is a mean-over-area and CANNOT be
    added up across a partition (a large low-`mae` region out-masses a small high-`mae` one), so the
    error-budget table needs `mae` *and* the bad fraction side by side.
    """
    x0, y0, x1, y1 = reg
    x0, y0 = max(0, x0), max(0, y0)
    x1, y1 = min(w, x1), min(h, y1)
    if (x1 - x0) <= 0 or (y1 - y0) <= 0:
        return None
    n = 0
    sir = sig = sib = 0
    sbr = sbg = sbb = 0
    sla = slb = 0.0
    sqa = sqb = 0.0
    dsum = 0
    eq = 0
    bad = 0
    maxd = 0
    for y in range(y0, y1):
        base = y * w
        for x in range(x0, x1):
            if mask is not None and not mask[base + x]:
                continue
            n += 1
            o = (base + x) * 3
            ar, ag, ab = pa[o], pa[o + 1], pa[o + 2]
            br, bg, bb = pb[o], pb[o + 1], pb[o + 2]
            sir += ar; sig += ag; sib += ab
            sbr += br; sbg += bg; sbb += bb
            la = (ar + ag + ab) / 3.0
            lb = (br + bg + bb) / 3.0
            sla += la; sqa += la * la
            slb += lb; sqb += lb * lb
            dr, dg, db = abs(ar - br), abs(ag - bg), abs(ab - bb)
            dsum += dr + dg + db
            m = dr if dr >= dg and dr >= db else (dg if dg >= db else db)
            if m > maxd:
                maxd = m
            if metric == 'max':
                isbad = m > thresh
            elif metric == 'mean':
                isbad = (dr + dg + db) / 3.0 > thresh
            elif metric == 'sum':
                isbad = (dr + dg + db) > thresh
            else:
                isbad = dr > thresh and dg > thresh and db > thresh
            if isbad:
                bad += 1
            eq += 1 if (ar == br and ag == bg and ab == bb) else 0
    if n == 0:
        return None
    def sd(s, sq):
        m = s / n
        v = sq / n - m * m
        return (v ** 0.5) if v > 0 else 0.0
    return {
        'n': n,
        'a_mean': (sir / n, sig / n, sib / n), 'b_mean': (sbr / n, sbg / n, sbb / n),
        'a_sd': sd(sla, sqa), 'b_sd': sd(slb, sqb),
        'mae': dsum / (3.0 * n), 'eq_pct': 100.0 * eq / n,
        'bad_pct': 100.0 * bad / n, 'max_delta': maxd,
    }


LUMA_BUCKETS = [(0, 25), (25, 50), (50, 75), (75, 100), (100, 125), (125, 256)]

# Gradient buckets are on the REFERENCE's own local gradient magnitude (max |Δluma| over the 4
# neighbours, so a 1-luma rounding step lands in bucket 0 and a hard texture edge lands in the top
# one). Upper bounds are inclusive-exclusive except the last.
GRAD_BUCKETS = [(0, 1), (1, 2), (2, 4), (4, 8), (8, 16), (16, 256)]


def by_luma_stats(w, h, pa, pb, reg, mask=None):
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
            if mask is not None and not mask[base + x]:
                continue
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


def by_grad_stats(w, h, pa, pb, reg, mask=None):
    """Residual conditioned on the REFERENCE's own local gradient magnitude.

    The discriminator this exists for (3DS-6): a residual whose mean is already right while the
    region's luma sd is low can be either (i) a FILTER/SAMPLING difference -- the arm that smooths
    loses energy only where the reference HAS high-frequency content, so the residual grows with
    |grad A| -- or (ii) a uniform compression of the AC component (e.g. a blend toward a constant),
    which also grows with |grad A| but leaves `sd B / sd A` the same in every bucket. The two rows
    that separate them are `resid` (absolute) and `sdB/sdA` (relative): a filter shows a FALLING
    ratio with gradient, a uniform AC compression a FLAT one. `--by-luma` answers the additive-vs-
    blend question; this answers filter-vs-compression.
    """
    x0, y0, x1, y1 = reg
    x0, y0 = max(0, x0), max(1, y0)
    x1, y1 = min(w, x1), min(h, y1 - 1)
    acc = [{'n': 0, 'sg': 0.0, 'sd': 0.0, 'sdd': 0.0, 'sa': 0.0, 'saa': 0.0, 'sb': 0.0, 'sbb': 0.0}
           for _ in GRAD_BUCKETS]
    for y in range(y0, y1):
        base = y * w
        for x in range(x0, x1):
            if mask is not None and not mask[base + x]:
                continue
            o = (base + x) * 3
            la = (pa[o] + pa[o + 1] + pa[o + 2]) / 3.0
            lb = (pb[o] + pb[o + 1] + pb[o + 2]) / 3.0
            gl = 0.0
            for dy, dx in ((0, -1), (0, 1), (-1, 0), (1, 0)):
                q = ((y + dy) * w + (x + dx)) * 3
                lq = (pa[q] + pa[q + 1] + pa[q + 2]) / 3.0
                d = la - lq
                if d < 0:
                    d = -d
                if d > gl:
                    gl = d
            for i, (lo, hi) in enumerate(GRAD_BUCKETS):
                if lo <= gl < hi:
                    a = acc[i]
                    dd = lb - la
                    a['n'] += 1
                    a['sg'] += gl
                    a['sd'] += dd
                    a['sdd'] += dd * dd
                    a['sa'] += la; a['saa'] += la * la
                    a['sb'] += lb; a['sbb'] += lb * lb
                    break

    def sd(s, sq, n):
        m = s / n
        v = sq / n - m * m
        return (v ** 0.5) if v > 0 else 0.0
    rows = []
    for (lo, hi), a in zip(GRAD_BUCKETS, acc):
        if a['n'] == 0:
            continue
        n = a['n']
        sda = sd(a['sa'], a['saa'], n)
        sdb = sd(a['sb'], a['sbb'], n)
        rows.append({'grad': f'{lo}-{hi - 1 if hi < 256 else "+"}', 'n': n,
                     'g_mean': a['sg'] / n,
                     'a_sd': sda, 'b_sd': sdb,
                     'ratio': (sdb / sda) if sda > 0 else 0.0,
                     'resid': a['sd'] / n,
                     'resid_sd': sd(a['sd'], a['sdd'], n)})
    return rows


# Buckets for `--by-cond`, on |B - C| up to a 1-luma rounding step. The 0-0 bucket matters: it is the
# population where the ablated term contributes NOTHING, i.e. where an "unfogged colour" error would have
# to live. Bounds are inclusive-exclusive except the last.
COND_BUCKETS = [(0, 1), (1, 2), (2, 4), (4, 8), (8, 16), (16, 256)]


def build_cond_mask(w, h, pb, pc, cond_max):
    """One byte per pixel: 1 = inside the `--cond-max` population (ablated-term share `|B - C| <= cond_max`).

    Same share definition as `--by-cond`'s buckets (mean-channel luma of `B - C`), so a bucket boundary
    read off that table selects exactly the population asked for here. `cond_max 0` keeps only pixels the
    ablated term does not touch at all (bit-identical between B and C); the default `None` keeps everything.
    """
    m = bytearray(w * h)
    for p in range(w * h):
        o = p * 3
        share = (abs(pb[o] - pc[o]) + abs(pb[o + 1] - pc[o + 1]) + abs(pb[o + 2] - pc[o + 2])) / 3.0
        if share <= cond_max:
            m[p] = 1
    return m


def by_cond_stats(w, h, pa, pb, pc, reg):
    """Residual conditioned on a THIRD arm's own contribution: |B - C| in mean-channel luma.

    C is arm B with ONE term ablated (e.g. `nativefog 0`), so |B - C| is that term's per-pixel share and
    the buckets are "how much of this pixel does the term account for". Two readings:

      * the residual `B - A` collapsing to ~0 in the TOP bucket and carrying the mass in bucket 0 means the
        term's own population is already right and the error lives where the term does nothing -- for the
        fog stage that is the unfogged combiner output (`texel * shade * constant`), which moves the search
        off the fog and onto the TEV chain;
      * the residual living in the SAME buckets as the term means the term is where the difference is made,
        and its magnitude/placement is the owner.

    `C == B %` is the ablation's own coverage in the bucket (pixels the term does not touch at all), which
    is why bucket 0 is not automatically "the shared Fast3D content" -- it also holds native draws whose
    factor is ~0 (iter 153 §3 measured the near band as exactly that).
    """
    x0, y0, x1, y1 = reg
    x0, y0 = max(0, x0), max(0, y0)
    x1, y1 = min(w, x1), min(h, y1)
    acc = [{'n': 0, 'sab': 0.0, 'sdd': 0.0, 'sa': 0.0, 'saa': 0.0, 'sb': 0.0, 'sbb': 0.0,
            'sd': 0.0, 'sabs': 0.0, 'eq': 0} for _ in COND_BUCKETS]
    for y in range(y0, y1):
        base = y * w
        for x in range(x0, x1):
            o = (base + x) * 3
            la = (pa[o] + pa[o + 1] + pa[o + 2]) / 3.0
            lb = (pb[o] + pb[o + 1] + pb[o + 2]) / 3.0
            lc = (pc[o] + pc[o + 1] + pc[o + 2]) / 3.0
            share = lb - lc
            if share < 0:
                share = -share
            for i, (lo, hi) in enumerate(COND_BUCKETS):
                if lo <= share < hi:
                    a = acc[i]
                    d = lb - la
                    a['n'] += 1
                    a['sab'] += share
                    a['sd'] += d
                    a['sdd'] += d * d
                    a['sa'] += la; a['saa'] += la * la
                    a['sb'] += lb; a['sbb'] += lb * lb
                    a['sabs'] += (abs(pa[o] - pb[o]) + abs(pa[o + 1] - pb[o + 1])
                                  + abs(pa[o + 2] - pb[o + 2])) / 3.0
                    a['eq'] += 1 if (pb[o] == pc[o] and pb[o + 1] == pc[o + 1]
                                     and pb[o + 2] == pc[o + 2]) else 0
                    break

    def sd(s, sq, nn):
        m = s / nn
        v = sq / nn - m * m
        return (v ** 0.5) if v > 0 else 0.0

    nrect = sum(a['n'] for a in acc) or 1
    rows = []
    for (lo, hi), a in zip(COND_BUCKETS, acc):
        if a['n'] == 0:
            continue
        nn = a['n']
        sda = sd(a['sa'], a['saa'], nn)
        sdb = sd(a['sb'], a['sbb'], nn)
        rows.append({'share': f'{lo}-{hi - 1 if hi < 256 else "+"}', 'n': nn,
                     'pct': 100.0 * nn / nrect,
                     'share_mean': a['sab'] / nn,
                     'c_eq_pct': 100.0 * a['eq'] / nn,
                     'mae': a['sabs'] / nn,
                     'a_sd': sda, 'b_sd': sdb,
                     'ratio': (sdb / sda) if sda > 0 else 0.0,
                     'resid': a['sd'] / nn,
                     'resid_sd': sd(a['sd'], a['sdd'], nn)})
    return rows


def sweep_scale_stats(w, h, pa, pb, pc, reg, lo, hi, step):
    """Predict every arm `B(s) = B + (s-1)*(B - C)` and score it against A.

    Exact for a TERMINAL lerp stage whose ablation C removes it (see the module docstring). Returns one row
    per `s` with `mae` and `bad_pct` (metric `max`, thresh 10 -- the frame verdict's own definition, passed
    in so the caller can override). The value this function exists for is the ARGMIN: if the best `s` is
    within noise of 1.0, no arm on that scalar can pay for a boot, which retires a family by arithmetic.
    """
    x0, y0, x1, y1 = reg
    x0, y0 = max(0, x0), max(0, y0)
    x1, y1 = min(w, x1), min(h, y1)
    rows = []
    ns = int(round((hi - lo) / step)) + 1
    for i in range(ns):
        s = lo + i * step
        if s < 0:
            continue
        tot = 0.0
        bad = 0
        cnt = 0
        for y in range(y0, y1):
            base = y * w
            for x in range(x0, x1):
                o = (base + x) * 3
                ds = 0
                mx = 0
                for ch in range(3):
                    v = pb[o + ch] + (s - 1.0) * (pb[o + ch] - pc[o + ch])
                    if v < 0:
                        v = 0
                    elif v > 255:
                        v = 255
                    d = abs(pa[o + ch] - v)
                    ds += d
                    if d > mx:
                        mx = d
                tot += ds
                if mx > 10:
                    bad += 1
                cnt += 1
        if cnt == 0:
            continue
        rows.append({'s': round(s, 3), 'mae': tot / (3.0 * cnt), 'bad_pct': 100.0 * bad / cnt})
    return rows


def project_stats(w, h, pa, pb, pc, reg, null_shifts):
    """How much of the residual is aligned with `B - C`, with the NULL controls that make it readable.

    One free `k` per pixel, L1-minimised over a fixed grid: `after = |(A-B) - k*(B-C)|`. A free parameter
    on three channels always reduces the error, and the amount it reduces by is dominated by that freedom
    rather than by the direction being right -- so the same fit is run with `B - C` sampled from a shifted
    pixel (a direction that means nothing) and both numbers are returned and printed together.
    """
    x0, y0, x1, y1 = reg
    x0, y0 = max(0, x0), max(0, y0)
    x1, y1 = min(w, x1), min(h, y1)
    ks = [v / 20.0 for v in range(-40, 41)]
    out = []
    for label, (dx, dy) in [('real', (0, 0))] + [(f'null{dx:+d}{dy:+d}', (dx, dy)) for dx, dy in null_shifts]:
        n = 0
        se = 0.0
        sr = 0.0
        for y in range(y0, y1):
            base = y * w
            for x in range(x0, x1):
                o = (base + x) * 3
                qx, qy = (x + dx) % w, (y + dy) % h
                oq = (qy * w + qx) * 3
                bc = (pb[oq] - pc[oq], pb[oq + 1] - pc[oq + 1], pb[oq + 2] - pc[oq + 2])
                share = (abs(bc[0]) + abs(bc[1]) + abs(bc[2])) / 3.0
                if share < 8.0:
                    continue
                ab = (pa[o] - pb[o], pa[o + 1] - pb[o + 1], pa[o + 2] - pb[o + 2])
                n += 1
                se += (abs(ab[0]) + abs(ab[1]) + abs(ab[2])) / 3.0
                best = None
                for k in ks:
                    v = (abs(ab[0] - k * bc[0]) + abs(ab[1] - k * bc[1])
                         + abs(ab[2] - k * bc[2])) / 3.0
                    if best is None or v < best:
                        best = v
                sr += best
        if n == 0:
            continue
        out.append({'arm': label, 'n': n, 'mae_before': se / n, 'mae_after': sr / n,
                    'reached_pct': 100.0 * (1.0 - sr / se)})
    return out


def shift_stats(w, h, pa, pb, reg, rng, mask=None):
    """Exhaustive integer-offset test: `mae` of A against B sampled at (x+dx, y+dy).

    This is the cheap way to KILL the geometric family before spending a boot on it (port playbook:
    "exhaustive shift beats any argument about geometry"). If a nonzero offset beats the identity the
    residual is an image-space DISPLACEMENT (viewport, stitch, subpixel); if the identity is the global
    minimum over the whole +/-rng window, no integer displacement explains it and the residual is a
    per-pixel VALUE difference. The identity is always included.
    """
    x0, y0, x1, y1 = reg
    x0, y0 = max(0, x0), max(0, y0)
    x1, y1 = min(w, x1), min(h, y1)
    rows = []
    for dy in range(-rng, rng + 1):
        for dx in range(-rng, rng + 1):
            s = n = 0
            for y in range(y0, y1):
                yy = y + dy
                if yy < 0 or yy >= h:
                    continue
                for x in range(x0, x1):
                    xx = x + dx
                    if xx < 0 or xx >= w:
                        continue
                    oa = (y * w + x) * 3
                    if mask is not None and not mask[y * w + x]:
                        continue
                    ob = (yy * w + xx) * 3
                    s += abs(pa[oa] - pb[ob]) + abs(pa[oa + 1] - pb[ob + 1]) + abs(pa[oa + 2] - pb[ob + 2])
                    n += 3
            if n:
                rows.append({'dx': dx, 'dy': dy, 'mae': s / n, 'n': n // 3})
    rows.sort(key=lambda r: r['mae'])
    ident = next(r for r in rows if r['dx'] == 0 and r['dy'] == 0)
    return rows, ident


def scanline_stats(w, h, pa, pb, y, x0, x1):
    """A 1-px horizontal slice: per-x luma for both arms, plus the best 1-D integer shift.

    WHY THIS EXISTS (iter 160): iter 159 §5 named this as the next unit. A 6x4 probe lattice at 8x12 px
    spacing aliased against a 6-16 px feature (its own residuals alternated +1.0/-36.0/-12.0 at 12 px
    steps, R^2=0.254), so the "16.7 px displaced peak" it reported was an INFERENCE from a 5x5 box-mean,
    not a measured shift. A 1-px row resolves the feature: the profiles below show whether B is A
    SHIFTED (same shape, moved) or a different shape at the same place. The 1-D shift column is the
    same identity-is-the-minimum test as `--shift`, restricted to x (a horizontal displacement is what
    a viewmodel-stitch error would be). `--shift` already answers "any displacement" over 2-D; this
    answers "what does the profile actually look like" for the reader who needs to see the edge.

    Returns (rows, best) where rows = [(x, la, lb)] and best = {'dx','mae','gain','n'}.
    """
    x0, x1 = max(0, x0), min(w, x1)
    if not (0 <= y < h) or x1 <= x0:
        return [], None
    rows = []
    for x in range(x0, x1):
        o = (y * w + x) * 3
        la = (pa[o] * 77 + pa[o + 1] * 150 + pa[o + 2] * 29) >> 8
        lb = (pb[o] * 77 + pb[o + 1] * 150 + pb[o + 2] * 29) >> 8
        rows.append((x, la, lb))
    # best 1-D shift d: B(x) vs A(x+d), excluding edges so every trial has the same support
    span = x1 - x0
    best = {'dx': 0, 'mae': None, 'gain': 0.0, 'n': 0}
    ident_mae = None
    for d in range(-span // 2, span // 2 + 1):
        s = n = 0
        for x in range(x0, x1):
            xa = x + d
            if xa < x0 or xa >= x1:
                continue
            oa = (y * w + xa) * 3
            ob = (y * w + x) * 3
            la = (pa[oa] * 77 + pa[oa + 1] * 150 + pa[oa + 2] * 29) >> 8
            lb = (pb[ob] * 77 + pb[ob + 1] * 150 + pb[ob + 2] * 29) >> 8
            s += abs(lb - la)
            n += 1
        if n < span // 2:
            continue
        m = s / n
        if d == 0:
            ident_mae = m
        if best['mae'] is None or m < best['mae']:
            best = {'dx': d, 'mae': m, 'gain': 0.0, 'n': n}
    if ident_mae is not None and best['mae'] is not None:
        best['gain'] = ident_mae - best['mae']
    return rows, best


def read_pgm(path):
    """Read a binary PGM (P5). Returns (w, h, data)."""
    d = open(path, 'rb').read()
    toks, i = [], 0
    while len(toks) < 4:
        while i < len(d) and d[i:i + 1].isspace():
            i += 1
        if d[i:i + 1] == b'#':
            while i < len(d) and d[i:i + 1] != b'\n':
                i += 1
            continue
        j = i
        while j < len(d) and not d[j:j + 1].isspace():
            j += 1
        toks.append(d[i:j]); i = j
    while i < len(d) and d[i:i + 1].isspace():
        i += 1
    if toks[0] != b'P5':
        raise SystemExit(f"{path}: not a binary PGM (got {toks[0]!r})")
    w, h = int(toks[1]), int(toks[2])
    return w, h, d[i:i + w * h]


def read_ownmat_log(path):
    """Parse the `[tgfx3ds] ownmat <id> cc=.. fl=.. nst=.. fog=.. tex=..` lines c3d_owner_dump writes."""
    tab = {}
    try:
        for line in open(path, 'r', errors='replace'):
            if 'ownmat ' not in line:
                continue
            f = line.split('ownmat ', 1)[1].split()
            if not f:
                continue
            rec = {'id': int(f[0])}
            for kv in f[1:]:
                if '=' in kv:
                    k, v = kv.split('=', 1)
                    try:
                        rec[k] = int(v, 16) if k == 'fl' else int(v)
                    except ValueError:
                        rec[k] = v
            tab[rec['id']] = rec
    except OSError:
        pass
    return tab


def owner_cell_in_scope(cx, cy, pm, rect, cond, share_min):
    """Lattice-cell scope filter for the `--owner*` analyses (iter 164).

    `rect` restricts by the cell's capture-space CENTER, so a band/partition rect selects exactly the
    cells whose probe window sits in that region. `cond`+`share_min` keep only cells whose window MEAN
    |B - C| luma (the ablated term's own share, same definition `--by-cond` buckets) is at least
    `share_min`. The two compose, which is what lets one run ask the iter-163 §5 question -- *are the
    heavy-fog cells at the frame's vertical extremes owned by the same materials as the interior's?* --
    without a second instrument: same share band, different screen Position.
    """
    if rect is not None:
        x0, y0, x1, y1 = rect
        if not (x0 <= cx < x1 and y0 <= cy < y1):
            return False
    if cond is not None and share_min is not None:
        w, h, pc = cond
        # a 1-px probe at the cell centre: cheap, and the cell's window is already averaged below.
        o = (cy * w + cx) * 3
        share = (abs(pm[o] - pc[o]) + abs(pm[o + 1] - pc[o + 1]) +
                 abs(pm[o + 2] - pc[o + 2])) / 3.0
        if share < share_min:
            return False
    return True


def owner_stats(w, h, pa, pb, own, win, pm=None, rect=None, cond=None, share_min=None):
    """Per-material residual over the owner lattice. See the `--owner` doc block.

    `pm` is the arm the cond-share is measured against (the ablated C for `--owner-cond`)."""
    ow, oh, om = own
    sx, sy = max(1, w // ow), max(1, h // oh)
    acc = {}
    for j in range(oh):
        for i in range(ow):
            m = om[j * ow + i]
            if not m:
                continue
            cx, cy = i * sx + sx // 2, j * sy + sy // 2
            x0, x1 = max(0, cx - win), min(w, cx + win + 1)
            y0, y1 = max(0, cy - win), min(h, cy + win + 1)
            if x0 >= x1 or y0 >= y1:
                continue
            if not owner_cell_in_scope(cx, cy, pm if pm is not None else pb, rect, cond, share_min):
                continue
            s = n = 0
            la = []
            lb = []
            for y in range(y0, y1):
                for x in range(x0, x1):
                    oa = (y * w + x) * 3
                    ob = oa
                    s += (abs(pa[oa] - pb[ob]) + abs(pa[oa + 1] - pb[ob + 1]) +
                          abs(pa[oa + 2] - pb[ob + 2]))
                    n += 3
                    la.append(0.299 * pa[oa] + 0.587 * pa[oa + 1] + 0.114 * pa[oa + 2])
                    lb.append(0.299 * pb[ob] + 0.587 * pb[ob + 1] + 0.114 * pb[ob + 2])
            if not n:
                continue
            ma, mb = sum(la) / len(la), sum(lb) / len(lb)
            sda = (sum((v - ma) ** 2 for v in la) / len(la)) ** 0.5
            sdb = (sum((v - mb) ** 2 for v in lb) / len(lb)) ** 0.5
            a = acc.setdefault(m, {'n': 0, 'mae': 0.0, 'sda': 0.0, 'sdb': 0.0, 'signed': 0.0})
            a['n'] += 1
            a['mae'] += s / n
            a['sda'] += sda
            a['sdb'] += sdb
            a['signed'] += mb - ma
    rows = []
    for m, a in acc.items():
        k = a['n']
        rows.append({'mat': m, 'probes': k, 'mae': a['mae'] / k, 'sda': a['sda'] / k,
                     'sdb': a['sdb'] / k, 'signed': a['signed'] / k,
                     'sd_ratio': (a['sdb'] / a['sda']) if a['sda'] > 1e-9 else float('nan')})
    rows.sort(key=lambda r: -r['mae'])
    return rows


def owner_loser_split(w, h, pa, pb, own, loser, win):
    """Split each winner material's lattice cells by whether a DIFFERENT material is stacked behind.

    The iter-154 §4 probe. `--owner` says which draw owns a cell; `ownloser.pgm` (written beside
    `ownermap.pgm` by `c3d_owner_dump`) says the second-nearest material there. For each winner `m`
    this splits its cells into
        same  : loser == m  -> the two nearest triangles are the same material (a single surface)
        over  : loser != m  -> a different material is covered just behind the winner
    and reports each group's probe count, mean `mae`, mean SIGNED residual and mean `dz = z2 - z1`.

    The decision this buys: if a material's large residual lives in `over` while `same` is flat, the
    residual is OVERDRAW (a different set of covering draws), not shading — and the loser histogram
    names the draws doing the covering. If both groups look the same, the material's residual is its
    own realization and the covering-set family is dead for it.
    """
    ow, oh, om = own
    lm = loser[2]
    sx, sy = max(1, w // ow), max(1, h // oh)
    acc = {}
    for j in range(oh):
        for i in range(ow):
            m = om[j * ow + i]
            if not m:
                continue
            l = lm[j * ow + i]
            cx, cy = i * sx + sx // 2, j * sy + sy // 2
            x0, x1 = max(0, cx - win), min(w, cx + win + 1)
            y0, y1 = max(0, cy - win), min(h, cy + win + 1)
            if x0 >= x1 or y0 >= y1:
                continue
            key = 'same' if (l == m or l == 0) else 'over'
            a = acc.setdefault(m, {'same': [0, 0.0, 0.0], 'over': [0, 0.0, 0.0], 'losers': {}})
            s = n = 0
            for y in range(y0, y1):
                for x in range(x0, x1):
                    o = (y * w + x) * 3
                    s += (abs(pa[o] - pb[o]) + abs(pa[o + 1] - pb[o + 1]) +
                          abs(pa[o + 2] - pb[o + 2]))
                    n += 3
            if not n:
                continue
            g = a[key]
            g[0] += 1
            g[1] += s / n
            g[2] += n  # unused placeholder; keep tuples simple
            if key == 'over':
                a['losers'][l] = a['losers'].get(l, 0) + 1
    rows = []
    for m, a in acc.items():
        ns, ms = a['same'][0], a['same'][1]
        no, mo = a['over'][0], a['over'][1]
        rows.append({'mat': m,
                     'n_same': ns, 'mae_same': (ms / ns) if ns else float('nan'),
                     'n_over': no, 'mae_over': (mo / no) if no else float('nan'),
                     'losers': sorted(a['losers'].items(), key=lambda kv: -kv[1])[:6]})
    def _v(x):
        return 0.0 if (x != x) else x
    rows.sort(key=lambda r: -max(_v(r['mae_same']), _v(r['mae_over'])))
    return rows


def owner_rgb_stats(w, h, pa, pb, own, win, cconst):
    """Per-material PER-CHANNEL residual over the owner lattice — the mix-vs-gain discriminator.

    `--owner` prints luma only and `--region` fits a slope the tool's own docstring warns is
    ill-conditioned. The per-channel split needs neither: if the native arm differs from the reference
    by a bounded MIX toward a constant colour C (a combiner/fog/envelope constant, a partially
    transparent overlay, an un-written layer), then for each channel
        k_c = (B_c - A_c) / (C_c - A_c)
    is the same number, so `k` is well defined per pixel and its CHANNEL SPREAD is the test. A
    proportional GAIN (shade/lighting) instead gives k_c that tracks (C_c - A_c), i.e. a wide spread
    and no single k. Channels within 8 levels of C are skipped (there k is 1/0).
    Printed per material: mean A and B per channel, the signed residual per channel, and k's mean /
    spread / population.
    """
    ow, oh, om = own
    sx, sy = max(1, w // ow), max(1, h // oh)
    acc = {}
    for j in range(oh):
        for i in range(ow):
            m = om[j * ow + i]
            if not m:
                continue
            cx, cy = i * sx + sx // 2, j * sy + sy // 2
            x0, x1 = max(0, cx - win), min(w, cx + win + 1)
            y0, y1 = max(0, cy - win), min(h, cy + win + 1)
            a = acc.setdefault(m, {'n': 0, 'sa': [0, 0, 0], 'sb': [0, 0, 0],
                                   'k': 0.0, 'k2': 0.0, 'kn': 0})
            for y in range(y0, y1):
                for x in range(x0, x1):
                    o = (y * w + x) * 3
                    for c in range(3):
                        a['sa'][c] += pa[o + c]
                        a['sb'][c] += pb[o + c]
                    a['n'] += 1
                    for c in range(3):
                        dc = cconst[c] - pa[o + c]
                        if abs(dc) <= 8:
                            continue
                        a['k'] += (pb[o + c] - pa[o + c]) / dc
                        a['k2'] += ((pb[o + c] - pa[o + c]) / dc) ** 2
                        a['kn'] += 1
    rows = []
    for m, a in acc.items():
        if not a['n']:
            continue
        n = a['n']
        am = [v / n for v in a['sa']]
        bm = [v / n for v in a['sb']]
        kn = a['kn']
        km = a['k'] / kn if kn else float('nan')
        kv = max(0.0, (a['k2'] / kn) - km * km) ** 0.5 if kn else float('nan')
        rows.append({'mat': m, 'n': n, 'a': am, 'b': bm, 'd': [bm[c] - am[c] for c in range(3)],
                     'k': km, 'k_sd': kv, 'k_n': kn})
    rows.sort(key=lambda r: -max(abs(v) for v in r['d']))
    return rows


def read_patch_log(path):
    """Parse the `[tgfx3ds] patchp ...` probe lines c3d_census_report writes (iter 159).

    One line per (probe, covering material), nearest z first. The device cannot say what either arm
    rendered at those pixels (it has no reference arm), so the lines are joined to the two captures here.
    """
    rows = []
    try:
        for line in open(path, 'r', errors='replace'):
            i = line.find('patchp ')
            if i < 0:
                continue
            rec = {}
            for tok in line[i + 8:].split():
                if '=' not in tok:
                    continue
                k, v = tok.split('=', 1)
                rec[k] = v
            rows.append(rec)
    except OSError:
        pass
    return rows


def patch_join(w, h, pa, pb, rows):
    """Join each probe's capture pixel to both arms and score the CPU model against each one.

    For every `patchp` row this reads A and B at the probe's `at=x,y`, decodes the native census's CPU
    prediction `pred` for that draw, and reports |pred-A| and |pred-B|. That split IS the two-branch
    attribution the 3DS-6 residue has needed since iter 158 §3:

      |pred-B| << |pred-A|  -> the CPU model reproduces the NATIVE arm: the deficit is in the model's
                               INPUTS (texel / uv / shade), not in the GPU's execution of it;
      |pred-A| << |pred-B|  -> the model reproduces the REFERENCE: the GPU is not executing that model
                               at that pixel (state / TEV / blend), which is a backend bug.

    Only exact for an UNLIT `texel x shade` material (`lit=0`), because a lit draw's shade is computed in
    the vertex shader and the census's `cn` lane is then the vertex colour, not the shade. Lit rows are
    still printed (they name the covering draw) but they are excluded from the summary.
    """
    out = []
    for rec in rows:
        try:
            at = rec['at'].split(',')
            x, y = int(float(at[0]) + 0.5), int(float(at[1]) + 0.5)
            pred = int(rec.get('pred', '0'), 16)
            p = int(rec.get('p', '0').split('/')[0])
            i = int(rec.get('i', '0'))
        except (KeyError, ValueError, IndexError):
            continue
        if not (0 <= x < w and 0 <= y < h):
            continue
        o = (y * w + x) * 3
        a = (pa[o], pa[o + 1], pa[o + 2])
        b = (pb[o], pb[o + 1], pb[o + 2])
        has_pred = pred != 0            # 0 is an ABSENCE (no texture / no GPU image), never black
        pr = ((pred >> 16) & 0xFF, (pred >> 8) & 0xFF, pred & 0xFF)
        dpa = dpb = None
        if has_pred:
            dpa = sum(abs(pr[c] - a[c]) for c in range(3)) / 3.0
            dpb = sum(abs(pr[c] - b[c]) for c in range(3)) / 3.0
        out.append({'p': p, 'i': i, 'at': (x, y),
                    'mat': int(rec.get('mat', '0')), 'cc': int(rec.get('cc', '0')),
                    'lit': int(rec.get('lit', '0')), 'txs': int(rec.get('txs', '-1')),
                    'a': a, 'b': b, 'pred': pr if has_pred else None,
                    'pred_a': dpa, 'pred_b': dpb,
                    'resid': sum(b[c] - a[c] for c in range(3)) / 3.0,
                    'luma_a': 0.299 * a[0] + 0.587 * a[1] + 0.114 * a[2]})
    out.sort(key=lambda r: (r['p'], r['i']))
    return out


def main(argv):
    args = [a for a in argv[1:]]
    metric, thresh, cells, as_json = 'max', 10, 0, False
    by_luma = False
    by_grad = False
    cond_path = None
    sweep_path = None
    project_path = None
    sweep_rng = (-0.20, 1.40, 0.05)
    shift_rng = -1
    owner_path = None
    owner_log = None
    owner_win = 2
    owner_rgb = None
    owner_loser = None
    owner_rect = None
    owner_cond = None
    owner_share = None
    cond_max = None
    cond_max_path = None
    patch_log = None
    scanline = None
    partition = False
    regions = []
    region_names = []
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
            k += 1; regions.append(parse_region(args[k])); region_names.append(None)
        elif a == '--partition':
            partition = True
        elif a == '--by-luma':
            by_luma = True
        elif a == '--by-grad':
            by_grad = True
        elif a == '--cond-max':
            k += 1; cond_max = float(args[k])
            k += 1; cond_max_path = args[k]
        elif a == '--by-cond':
            k += 1; cond_path = args[k]
        elif a == '--sweep-scale':
            k += 1; sweep_path = args[k]
        elif a == '--project':
            k += 1; project_path = args[k]
        elif a == '--shift':
            k += 1; shift_rng = int(args[k])
        elif a == '--owner':
            k += 1; owner_path = args[k]
        elif a == '--owner-log':
            k += 1; owner_log = args[k]
        elif a == '--owner-window':
            k += 1; owner_win = int(args[k])
        elif a == '--owner-rgb':
            k += 1; owner_rgb = args[k]
        elif a == '--owner-loser':
            k += 1; owner_loser = args[k]
        elif a == '--owner-rect':
            k += 1; owner_rect = parse_region(args[k])
        elif a == '--owner-cond':
            k += 1; owner_cond = args[k]
        elif a == '--owner-share':
            k += 1; owner_share = float(args[k])
        elif a == '--patch-log':
            k += 1; patch_log = args[k]
        elif a == '--scanline':
            k += 1
            p = args[k].split(',')
            if len(p) != 3:
                raise SystemExit(f"--scanline wants Y,X0,X1 (got {args[k]!r})")
            scanline = (int(p[0]), int(p[1]), int(p[2]))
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

    if partition:
        # The four named regions, as fractions of the frame (see the docstring). At 240x400 these
        # reproduce the prose rects exactly; on another size they keep their meaning.
        #   stripe   = near ground, left of the horizon column
        #   interior = the horizon/sky column (the region the reference and native arms share)
        #   top band / bottom band = the two frame-edge bands the residual lives in
        for nm, (fx0, fy0, fx1, fy1) in (
                ('stripe',   (0.00, 0.10, 0.40, 0.70)),
                ('interior', (0.40, 0.10, 1.00, 0.70)),
                ('topband',  (0.00, 0.00, 1.00, 0.10)),
                ('botband',  (0.00, 0.70, 1.00, 1.00))):
            regions.append((int(round(fx0 * w)), int(round(fy0 * h)),
                            int(round(fx1 * w)), int(round(fy1 * h))))
            region_names.append(nm)

    # `--cond-max N C.ppm`: keep only the pixels the ablated term does not reach (share `|B - C| <= N`).
    # Built before anything is scored, so every switch below is scoped by the same population.
    mask = None
    mask_n = n
    if cond_max_path is not None:
        wc, hc, pc_max = read_ppm(cond_max_path)
        if (wc, hc) != (w, h):
            raise SystemExit(f"--cond-max size mismatch: {wc}x{hc} vs {w}x{h}")
        mask = build_cond_mask(w, h, pb, pc_max, cond_max)
        mask_n = sum(mask)
        if mask_n == 0:
            raise SystemExit(f"--cond-max {cond_max} selects no pixel")
        if not as_json:
            print(f"population: --cond-max {cond_max:g} {cond_max_path} keeps {mask_n} of {n} px "
                  f"({100.0 * mask_n / n:.2f} %) -- every number below is over that subset")
            # The `--owner*` tables walk a probe LATTICE with their own window+scope rule and are NOT
            # filtered by this mask; say so rather than letting the population line apply to them by
            # implication (the honest-absence rule: an instrument that ignores the selection must say so).
            if owner_path or owner_log:
                print("           (--owner* tables below are NOT filtered by --cond-max; scope them with "
                      "--owner-rect / --owner-cond)")

    total = 0
    bad = 0
    changed = 0
    maxd = 0
    for p in range(n):
        if mask is not None and not mask[p]:
            continue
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

    mae = total / (3.0 * mask_n)
    bad_pct = 100.0 * bad / mask_n
    diff_pct = 100.0 * changed / mask_n

    # pixel-identical check must not depend on float formatting (and, when a population is selected, must
    # be stated over the SAME population -- "identical" over the whole frame would be a different claim)
    if mask is None:
        identical = (pa == pb)
    else:
        identical = all(pa[p * 3 + c] == pb[p * 3 + c]
                        for p in range(n) if mask[p] for c in range(3))

    out = {
        'a': files[0], 'b': files[1], 'w': w, 'h': h,
        'mae': round(mae, 4), 'bad_pct': round(bad_pct, 4),
        'diff_pct': round(diff_pct, 4), 'max_delta': maxd,
        'bad_metric': metric, 'bad_thresh': thresh, 'identical': identical,
        'population_n': mask_n,
        'cond_max': (None if cond_max_path is None else {'n': cond_max, 'c': cond_max_path}),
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
            named = any(region_names)
            print(f"  regions ({len(regions)}), half-open [x0,x1) x [y0,y1), capture pixels:")
            print((f"    {'name':>9} " if named else "    ") +
                  f"{'rect':>16} {'n':>7}  {'A mean RGB':>17} {'B mean RGB':>17} "
                  f"{'sd A/B':>13} {'eq%':>6} {'mae':>7} {'bad%':>7} {'maxd':>5}")
        for reg in regions:
            st = region_stats(w, h, pa, pb, reg, metric, thresh, mask=mask)
            if st is None:
                print(f"    {str(reg):>16}  (outside the frame)")
                continue
            am, bm = st['a_mean'], st['b_mean']
            if not as_json:
                pfx = f"    {(region_names[len(reg_out)] or '-'):>9} " if any(region_names) else "    "
                print(pfx +
                  f"{str(reg):>16} {st['n']:>7}  "
                  f"{am[0]:6.1f}/{am[1]:5.1f}/{am[2]:5.1f} {bm[0]:6.1f}/{bm[1]:5.1f}/{bm[2]:5.1f} "
                  f"{st['a_sd']:6.1f}/{st['b_sd']:5.1f} {st['eq_pct']:6.1f} {st['mae']:7.2f} "
                  f"{st['bad_pct']:7.2f} {st['max_delta']:5d}")
            reg_out.append({'name': region_names[len(reg_out)] if any(region_names) else None,
                            'rect': list(reg), 'n': st['n'],
                            'a_mean': [round(v, 2) for v in am],
                            'b_mean': [round(v, 2) for v in bm],
                            'a_sd': round(st['a_sd'], 2), 'b_sd': round(st['b_sd'], 2),
                            'eq_pct': round(st['eq_pct'], 2), 'mae': round(st['mae'], 4),
                            'bad_pct': round(st['bad_pct'], 4), 'max_delta': st['max_delta']})
    owner_out = []
    if owner_path:
        own = read_pgm(owner_path)
        cond = read_ppm(owner_cond) if owner_cond else None
        rows = owner_stats(w, h, pa, pb, own, owner_win,
                           pm=pb, rect=owner_rect, cond=cond, share_min=owner_share)
        tab = read_ownmat_log(owner_log) if owner_log else {}
        if not as_json:
            scope = []
            if owner_rect:
                scope.append(f"rect {owner_rect}")
            if owner_cond:
                scope.append(f"cond {owner_cond} share>={owner_share}")
            print(f"  per-material residual over the owner lattice {owner_path} "
                  f"({own[0]}x{own[1]}, window +-{owner_win})"
                  + (f" [{'; '.join(scope)}]" if scope else "") + ":")
            print(f"    {'mat':>5} {'probes':>7} {'mae':>7} {'sdA':>6} {'sdB':>6} {'sdB/sdA':>8} "
                  f"{'signed':>7}  cc  flags")
        for r in rows:
            t = tab.get(r['mat'], {})
            if not as_json:
                print(f"    {r['mat']:>5} {r['probes']:>7} {r['mae']:7.2f} {r['sda']:6.1f} "
                      f"{r['sdb']:6.1f} {r['sd_ratio']:8.2f} {r['signed']:+7.2f}  "
                      f"{t.get('cc', '-'):>2}  {t.get('fl', 0):08x}" if t else
                      f"    {r['mat']:>5} {r['probes']:>7} {r['mae']:7.2f} {r['sda']:6.1f} "
                      f"{r['sdb']:6.1f} {r['sd_ratio']:8.2f} {r['signed']:+7.2f}   ?  ?")
            owner_out.append({'mat': r['mat'], 'probes': r['probes'], 'mae': round(r['mae'], 4),
                              'sd_a': round(r['sda'], 2), 'sd_b': round(r['sdb'], 2),
                              'sd_ratio': round(r['sd_ratio'], 3) if r['sd_ratio'] == r['sd_ratio'] else None,
                              'signed': round(r['signed'], 2),
                              **{k: t[k] for k in ('cc', 'fl', 'nst', 'fog', 'tex') if k in t}})

    loser_out = []
    if owner_loser:
        # `--owner-loser ownloser.pgm` : the iter-154 §4 split — per winner material, cells with vs
        # without a DIFFERENT material stacked behind. Needs `--owner` for the winner map.
        own = read_pgm(owner_path)
        los = read_pgm(owner_loser)
        rows = owner_loser_split(w, h, pa, pb, own, los, owner_win)
        tab = read_ownmat_log(owner_log) if owner_log else {}
        if not as_json:
            print(f"  per-material OVERDRAW split (winner vs second-nearest cover, window +-{owner_win}):")
            print(f"    {'mat':>5} {'n_same':>7} {'mae_same':>9} {'n_over':>7} {'mae_over':>9}  "
                  f"cc  losers(mat:cells)")
        for r in rows:
            t = tab.get(r['mat'], {})
            ls = ' '.join(f"{lm}:{c}" for lm, c in r['losers']) or '-'
            if not as_json:
                ms = f"{r['mae_same']:9.2f}" if r['mae_same'] == r['mae_same'] else f"{'--':>9}"
                mo = f"{r['mae_over']:9.2f}" if r['mae_over'] == r['mae_over'] else f"{'--':>9}"
                print(f"    {r['mat']:>5} {r['n_same']:>7} {ms} {r['n_over']:>7} {mo}  "
                      f"{t.get('cc', '-'):>2}  {ls}")
            loser_out.append({'mat': r['mat'], 'n_same': r['n_same'],
                              'mae_same': round(r['mae_same'], 3) if r['mae_same'] == r['mae_same'] else None,
                              'n_over': r['n_over'],
                              'mae_over': round(r['mae_over'], 3) if r['mae_over'] == r['mae_over'] else None,
                              'losers': {str(k): v for k, v in r['losers']},
                              **{kk: t[kk] for kk in ('cc', 'fl') if kk in t}})

    rgb_out = []
    if owner_rgb:
        # `--owner-rgb R,G,B` : the constant to test the mix against (default the frame fog 80,80,64).
        cc = tuple(int(v) for v in owner_rgb.split(','))
        own = read_pgm(owner_path or owner_path)
        rows = owner_rgb_stats(w, h, pa, pb, own, owner_win, cc)
        tab = read_ownmat_log(owner_log) if owner_log else {}
        if not as_json:
            print(f"  per-material PER-CHANNEL residual (mix test against C={cc}):")
            print(f"    {'mat':>5} {'probes':>7} {'A r,g,b':>18} {'B r,g,b':>18} {'d r,g,b':>18}"
                  f" {'k':>7} {'k_sd':>6} {'kn':>6}  cc/fog")
        for r in rows:
            t = tab.get(r['mat'], {})
            if not as_json:
                fm = lambda v: ' '.join(f"{x:6.1f}" for x in v)
                print(f"    {r['mat']:>5} {r['n']:>7} {fm(r['a']):>18} {fm(r['b']):>18}"
                      f" {fm(r['d']):>18} {r['k']:7.3f} {r['k_sd']:6.3f} {r['k_n']:6}"
                      f"  cc={t.get('cc', '-')} fog={t.get('fog', '-')}")
            rgb_out.append({'mat': r['mat'], 'n': r['n'], 'a': [round(v, 1) for v in r['a']],
                            'b': [round(v, 1) for v in r['b']], 'd': [round(v, 1) for v in r['d']],
                            'k': round(r['k'], 4) if r['k'] == r['k'] else None,
                            'k_sd': round(r['k_sd'], 4) if r['k_sd'] == r['k_sd'] else None,
                            'k_n': r['k_n'],
                            **{kk: t[kk] for kk in ('cc', 'fog', 'nst') if kk in t}})

    luma_out = []
    scan_out = None
    if scanline is not None:
        sy, sx0, sx1 = scanline
        rows, best = scanline_stats(w, h, pa, pb, sy, sx0, sx1)
        if rows:
            if not as_json:
                print(f"  scanline y={sy} x=[{sx0},{sx1})  (per-x luma A/B; 1-D best shift)")
                print(f"    {'x':>4} {'A':>4} {'B':>4} {'B-A':>5}")
                for x, la, lb in rows:
                    print(f"    {x:>4} {la:>4} {lb:>4} {lb - la:+5d}")
                if best and best['mae'] is not None:
                    idmae = next((abs(lb - la) for _, la, lb in rows), None)
                    tag = ("  [identity is the minimum -> no 1-px horizontal displacement]"
                           if best['dx'] == 0 else "")
                    print(f"    1-D shift: best dx={best['dx']:+d} mae={best['mae']:.3f} "
                          f"gain={best['gain']:.3f}{tag}")
            scan_out = {'y': sy, 'x0': sx0, 'x1': sx1,
                        'rows': [{'x': x, 'a': la, 'b': lb} for x, la, lb in rows],
                        'best': (None if not best or best['mae'] is None else
                                 {'dx': best['dx'], 'mae': round(best['mae'], 4),
                                  'gain': round(best['gain'], 4)})}

    luma_out = []
    patch_out = []
    if patch_log:
        # `--patch-log boot.log`: the iter-159 probe lattice joined to both captures. See patch_join.
        rows = patch_join(w, h, pa, pb, read_patch_log(patch_log))
        if not as_json:
            print(f"  patch probes from {patch_log} ({len(rows)} covering entries); A/B read at each "
                  f"probe's capture pixel, `pred` = the native census's CPU model of that draw:")
            print(f"    {'p':>3} {'i':>2} {'at':>9} {'mat':>4} {'cc':>3} {'lit':>4} {'txs':>4} "
                  f"{'A r,g,b':>13} {'B r,g,b':>13} {'pred r,g,b':>13} {'|p-A|':>6} {'|p-B|':>6} {'B-A':>7}")
        for r in rows:
            if not as_json:
                fm = lambda v: f"{v[0]:3d},{v[1]:3d},{v[2]:3d}"
                pd_s = fm(r['pred']) if r['pred'] else '-'
                pa_s = f"{r['pred_a']:6.1f}" if r['pred_a'] is not None else f"{'--':>6}"
                pb_s = f"{r['pred_b']:6.1f}" if r['pred_b'] is not None else f"{'--':>6}"
                print(f"    {r['p']:>3} {r['i']:>2} {r['at'][0]:>4},{r['at'][1]:<4} {r['mat']:>4} "
                      f"{r['cc']:>3} {r['lit']:>4} {r['txs']:>4} {fm(r['a']):>13} {fm(r['b']):>13} "
                      f"{pd_s:>13} {pa_s} {pb_s} {r['resid']:+7.2f}")
            patch_out.append({'p': r['p'], 'i': r['i'], 'at': list(r['at']), 'mat': r['mat'],
                              'cc': r['cc'], 'lit': r['lit'], 'txs': r['txs'],
                              'a': list(r['a']), 'b': list(r['b']),
                              'pred': list(r['pred']) if r['pred'] else None,
                              'd_pred_a': round(r['pred_a'], 2) if r['pred_a'] is not None else None,
                              'd_pred_b': round(r['pred_b'], 2) if r['pred_b'] is not None else None,
                              'resid': round(r['resid'], 2)})
        win = [r for r in rows if r['i'] == 0 and r['lit'] == 0 and r['pred_a'] is not None]
        grp = {}
        for r in win:
            k2 = 'highlight' if r['luma_a'] >= 120.0 else 'rest'
            g = grp.setdefault(k2, {'n': 0, 'a': 0.0, 'b': 0.0, 'pa': 0.0, 'pb': 0.0})
            g['n'] += 1
            g['a'] += r['luma_a']
            g['b'] += 0.299 * r['b'][0] + 0.587 * r['b'][1] + 0.114 * r['b'][2]
            g['pa'] += r['pred_a']
            g['pb'] += r['pred_b']
        if not as_json:
            print("  winner probes (i=0, unlit -> `pred` is the exact model), split by A's own luma:")
        for k2 in ('highlight', 'rest'):
            g = grp.get(k2)
            if not g:
                if not as_json:
                    print(f"    {k2:>9}: no unlit winner probes")
                continue
            n = g['n']
            verdict = ('GPU not executing the model' if g['pb'] / n > g['pa'] / n
                       else 'model inputs, not the GPU')
            if not as_json:
                print(f"    {k2:>9}: n={n:2d}  A luma {g['a'] / n:6.1f}  B luma {g['b'] / n:6.1f}  "
                      f"|pred-A| {g['pa'] / n:5.1f}  |pred-B| {g['pb'] / n:5.1f}  -> {verdict}")
            patch_out.append({'group': k2, 'n': n,
                              'a_luma': round(g['a'] / n, 2), 'b_luma': round(g['b'] / n, 2),
                              'd_pred_a': round(g['pa'] / n, 2), 'd_pred_b': round(g['pb'] / n, 2),
                              'verdict': verdict})

    luma_out = []
    if by_luma:
        # Residual conditioned on A's own luma: the additive-vs-blend discriminator (see module docstring).
        rects = regions if regions else [(0, 0, w, h)]
        for reg in rects:
            rows = by_luma_stats(w, h, pa, pb, reg, mask=mask)
            if not rows:
                continue
            if not as_json:
                st = region_stats(w, h, pa, pb, reg, metric, thresh, mask=mask)
                print(f"  by-luma over {str(reg)} (bucket = A's mean-channel luma)" +
                      (f"; region luma sd A/B = {st['a_sd']:.2f}/{st['b_sd']:.2f}" if st else "") + ":")
                print(f"    {'A luma':>8} {'n':>7} {'A mean':>8} {'B mean':>8} "
                      f"{'resid B-A':>10} {'resid sd':>9}")
                for r in rows:
                    print(f"    {r['bucket']:>8} {r['n']:>7} {r['a_mean']:8.2f} {r['b_mean']:8.2f} "
                          f"{r['resid']:+10.2f} {r['resid_sd']:9.2f}")
            luma_out.append({'rect': list(reg), 'rows': [
                {k: (round(v, 2) if isinstance(v, float) else v) for k, v in r.items()} for r in rows]})

    grad_out = []
    cond_out = []
    if cond_path:
        # `--by-cond C.ppm`: residual conditioned on a THIRD arm's own per-pixel contribution |B - C|
        # (the ablation axis). See by_cond_stats.
        wc, hc, pc = read_ppm(cond_path)
        if (wc, hc) != (w, h):
            raise SystemExit(f"--by-cond size mismatch: {wc}x{hc} vs {w}x{h}")
        rects = regions if regions else [(0, 0, w, h)]
        for reg in rects:
            rows = by_cond_stats(w, h, pa, pb, pc, reg)
            if not rows:
                continue
            if not as_json:
                print(f"  by-cond over {str(reg)} (C = {cond_path}; bucket = |B - C| mean-channel luma,"
                      f" i.e. the ablated term's own share):")
                print(f"    {'|B-C|':>7} {'n':>7} {'% rect':>7} {'share':>6} {'C==B%':>6} "
                      f"{'mae':>7} {'sd A':>6} {'sd B':>6} {'sdB/sdA':>8} {'resid B-A':>10} {'resid sd':>9}")
                for r in rows:
                    print(f"    {r['share']:>7} {r['n']:>7} {r['pct']:>6.2f}% {r['share_mean']:6.2f} "
                          f"{r['c_eq_pct']:>6.1f} {r['mae']:7.2f} {r['a_sd']:6.2f} {r['b_sd']:6.2f} "
                          f"{r['ratio']:8.3f} {r['resid']:+10.2f} {r['resid_sd']:9.2f}")
            cond_out.append({'rect': list(reg), 'cond': cond_path, 'rows': [
                {k2: (round(v, 3) if isinstance(v, float) else v) for k2, v in r.items()} for r in rows]})

    grad_out = []
    sweep_out = []
    project_out = []
    for extra, keep in ((sweep_path, 'sweep'), (project_path, 'project')):
        if extra:
            we, he, pe = read_ppm(extra)
            if (we, he) != (w, h):
                raise SystemExit(f"--{keep} size mismatch: {we}x{he} vs {w}x{h}")
            if keep == 'sweep':
                rects = regions if regions else [(0, 0, w, h)]
                for reg in rects:
                    rows = sweep_scale_stats(w, h, pa, pb, pe, reg, *sweep_rng)
                    if not rows:
                        continue
                    best = min(rows, key=lambda r: r['mae'])
                    ident = min(rows, key=lambda r: abs(r['s'] - 1.0))
                    if not as_json:
                        print(f"  scale sweep over {str(reg)} (C = {extra}; predicted arm B(s) = B + (s-1)(B-C),"
                              f" exact for a terminal lerp stage):")
                        print(f"    {'s':>6} {'mae':>9} {'bad_pct':>9}")
                        for r in rows:
                            mark = '  <- optimum' if r is best else ('  <- shipped (s=1)' if r is ident else '')
                            print(f"    {r['s']:6.2f} {r['mae']:9.4f} {r['bad_pct']:8.2f}%{mark}")
                        print(f"    best s={best['s']:.2f}: mae {ident['mae']:.4f} -> {best['mae']:.4f} "
                              f"({100.0 * (1.0 - best['mae'] / ident['mae']):+.2f}% of the error), "
                              f"bad_pct {ident['bad_pct']:.2f}% -> {best['bad_pct']:.2f}%")
                    sweep_out.append({'rect': list(reg), 'cond': extra, 'rows': [
                        {'s': r['s'], 'mae': round(r['mae'], 4), 'bad_pct': round(r['bad_pct'], 4)}
                        for r in rows],
                        'best_s': best['s'], 'best_mae': round(best['mae'], 4),
                        'identity_mae': round(ident['mae'], 4)})
            else:
                rects = regions if regions else [(0, 0, w, h)]
                for reg in rects:
                    rows = project_stats(w, h, pa, pb, pe, reg, ((37, 91), (61, 13)))
                    if not rows:
                        continue
                    if not as_json:
                        real = rows[0]
                        nul = [r for r in rows[1:]]
                        worst = max(nul, key=lambda r: r['reached_pct']) if nul else None
                        print(f"  projection over {str(reg)} (C = {extra}; per-pixel free k on |(A-B) - k*(B-C)|,"
                              f" pixels with fog share >= 8):")
                        print(f"    {'arm':>10} {'n':>7} {'mae before':>11} {'mae after':>10} {'reached':>8}")
                        for r in rows:
                            print(f"    {r['arm']:>10} {r['n']:>7} {r['mae_before']:8.2f} {r['mae_after']:5.2f}"
                                  f" {r['reached_pct']:9.1f}%")
                        if worst:
                            print(f"    -> the NULL arms reach {worst['reached_pct']:.1f}% for free, so only the"
                                  f" EXCESS ({real['reached_pct'] - worst['reached_pct']:+.1f} pp) is evidence"
                                  f" that the residual is aligned with the fog direction.")
                    project_out.append({'rect': list(reg), 'cond': extra, 'rows': [
                        {'arm': r['arm'], 'n': r['n'], 'mae_before': round(r['mae_before'], 4),
                         'mae_after': round(r['mae_after'], 4),
                         'reached_pct': round(r['reached_pct'], 2)} for r in rows]})

    grad_out = []
    if by_grad:
        # Residual conditioned on A's own LOCAL GRADIENT: the filter-vs-compression discriminator
        # (see by_grad_stats). Rows: bucket, n, mean |grad A|, sd A/B, `sdB/sdA`, mean residual.
        rects = regions if regions else [(0, 0, w, h)]
        for reg in rects:
            rows = by_grad_stats(w, h, pa, pb, reg, mask=mask)
            if not rows:
                continue
            if not as_json:
                print(f"  by-grad over {str(reg)} (bucket = max |d luma| over the 4 neighbours of A):")
                print(f"    {'|grad A|':>10} {'n':>7} {'g mean':>7} {'A sd':>6} {'B sd':>6} "
                      f"{'sdB/sdA':>8} {'resid B-A':>10} {'resid sd':>9}")
                for r in rows:
                    print(f"    {r['grad']:>10} {r['n']:>7} {r['g_mean']:6.2f} {r['a_sd']:6.2f} "
                          f"{r['b_sd']:6.2f} {r['ratio']:8.3f} {r['resid']:+10.2f} {r['resid_sd']:9.2f}")
            grad_out.append({'rect': list(reg), 'rows': [
                {k: (round(v, 3) if isinstance(v, float) else v) for k, v in r.items()} for r in rows]})

    shift_out = []
    if shift_rng >= 0:
        # Exhaustive integer-offset test: the identity must be the minimum or the residual is a
        # DISPLACEMENT, not a value difference (see shift_stats).
        rects = regions if regions else [(0, 0, w, h)]
        for reg in rects:
            rows, ident = shift_stats(w, h, pa, pb, reg, shift_rng, mask=mask)
            best = rows[0]
            if not as_json:
                print(f"  shift over {str(reg)} (mae of A vs B sampled at x+dx,y+dy, |d| <= {shift_rng}):")
                print(f"    identity mae {ident['mae']:8.3f}   best ({best['dx']:+d},{best['dy']:+d}) "
                      f"mae {best['mae']:8.3f}   gain {ident['mae'] - best['mae']:6.3f}"
                      + ("  [identity is the minimum -> no integer displacement explains it]" if (best['dx'], best['dy']) == (0, 0) else ""))
                print("    top3: " + ", ".join(f"({r['dx']:+d},{r['dy']:+d}) {r['mae']:.3f}" for r in rows[:3]))
            shift_out.append({'rect': list(reg), 'rng': shift_rng,
                              'identity_mae': round(ident['mae'], 4),
                              'best': [best['dx'], best['dy']],
                              'best_mae': round(best['mae'], 4)})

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
                        if mask is not None and not mask[base + x]:
                            continue
                        o = (base + x) * 3
                        la = (pa[o] + pa[o + 1] + pa[o + 2]) / 3.0
                        lb = (pb[o] + pb[o + 1] + pb[o + 2]) / 3.0
                        s += lb - la
                        c += 1
                row.append(f"{s / c:+6.1f}" if c else f"{'--':>6}")
            print('    ' + ' '.join(row))

    if as_json:
        import json
        if reg_out:
            out['regions'] = reg_out
        if owner_out:
            out['owner'] = owner_out
        if loser_out:
            out['owner_loser'] = loser_out
        if luma_out:
            out['by_luma'] = luma_out
        if grad_out:
            out['by_grad'] = grad_out
        if cond_out:
            out['by_cond'] = cond_out
        if sweep_out:
            out['sweep'] = sweep_out
        if project_out:
            out['project'] = project_out
        if shift_out:
            out['shift'] = shift_out
        if scan_out:
            out['scanline'] = scan_out
        if patch_out:
            out['patch'] = patch_out
        print(json.dumps(out))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
