#!/usr/bin/env python3
"""state_trace_diff.py — compare two per-draw GPU state traces, field by field.

WHY: the native path's state ownership is moving off the Fast3D interpreter (the interpreter's
live `rsp`/`rdp` at the S2 marker). A PIXEL diff is far too coarse to verify that migration: the
first attempt at it produced an MP that matched the interpreter's element-for-element and a
byte-identical display list, yet the A/B went 16/16 PASS -> 0/16 PASS, because the modelview the
native path held was ONE FRAME STALE (`gSPMatrix` is a MOVEWORD that carries the matrix's
ADDRESS; the RSP copies the bytes at WALK time, and the game rebuilds its matrices every frame).

The trace (port/include/turok_statetrace.h) is the ORACLE: it records, per draw, the state a
native implementation must reproduce. This tool compares two such traces and names the offending
FIELD for the offending DRAW — the difference between a one-line fix and a day of bisection.

Usage:
  tools/state_trace_diff.py REF TRACE [NAT TRACE]

    With one trace, it summarises what the trace contains (a field census).
    With two, it compares them: every draw whose state differs is reported, with the
    differing fields named and the first few values shown.

The traces are aligned by (frame, draw) — NOT by line number — because the game's own state can
diverge between runs in a late, time-dependent frame, and a line-aligned diff would then report
every later draw as different when only the frame itself moved.
"""
import argparse
import sys
from collections import Counter, OrderedDict


def parse_line(line):
    """Parse one trace line into an OrderedDict of field -> value."""
    out = OrderedDict()
    for tok in line.split():
        if "=" not in tok:
            continue
        key, _, val = tok.partition("=")
        out[key] = val
    return out


def load(path):
    """Return {(frame, draw, src): fields} and the per-source draw counts."""
    recs = {}
    counts = Counter()
    with open(path, "r", errors="replace") as fh:
        for line in fh:
            line = line.strip()
            if not line:
                continue
            f = parse_line(line)
            key = (f.get("frame", "?"), f.get("draw", "?"), f.get("src", "?"))
            recs[key] = f
            counts[f.get("src", "?")] += 1
    return recs, counts


def num_eq(a, b, tol):
    """Compare two values, numerically when both parse as floats.

    The vector fields (mp, mv, proj, lc0.., lk0.., lax, lay, fog) are COMMA-SEPARATED LISTS, so
    they are compared element-wise. A whole-field float parse would raise and silently fall back
    to string equality — which would flag every vector field as different and hide the scalar
    differences that matter.
    """
    if a is None or b is None:
        return a == b
    if "," in a or "," in b:
        pa, pb = a.split(","), b.split(",")
        if len(pa) != len(pb):
            return False
        return all(num_eq(x, y, tol) for x, y in zip(pa, pb))
    try:
        fa, fb = float(a), float(b)
    except (TypeError, ValueError):
        return a == b
    # NaN == NaN is FALSE in IEEE, but for a STATE comparison two NaNs are the SAME value (the
    # interpreter's own state can be NaN on a frame where the game has not set it up yet). Flagging
    # those as differences would bury the real ones.
    if fa != fa and fb != fb:
        return True
    if tol <= 0:
        return fa == fb
    return abs(fa - fb) <= tol * max(1.0, abs(fa), abs(fb))


def diff_fields(ref, nat, tol, skip):
    """Return the list of field names that differ."""
    bad = []
    for key, rv in ref.items():
        if key in ("frame", "draw", "src") or key in skip:
            continue
        nv = nat.get(key)
        if nv is None:
            bad.append(key)
        elif not num_eq(rv, nv, tol):
            bad.append(key)
    # A field present only on the native side is also a difference.
    for key in nat:
        if key in ("frame", "draw", "src") or key in skip:
            continue
        if key not in ref:
            bad.append(key + " (native-only)")
    return bad


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("traces", nargs="+", metavar="TRACE",
                    help="one trace (a census), or two (REF then NAT)")
    ap.add_argument("--tol", type=float, default=1e-6,
                    help="relative tolerance for float fields (default 1e-6)")
    ap.add_argument("--max-report", type=int, default=20,
                    help="how many differing draws to list (default 20)")
    ap.add_argument("--skip", default="",
                    help="comma-separated field names to ignore")
    args = ap.parse_args()
    skip = {s for s in args.skip.split(",") if s}

    if len(args.traces) == 1:
        recs, counts = load(args.traces[0])
        print(f"{args.traces[0]}: {len(recs)} draw record(s)")
        for src, n in sorted(counts.items()):
            print(f"  src={src:<6} {n} draw(s)")
        fields = Counter()
        for f in recs.values():
            for k in f:
                if k not in ("frame", "draw", "src"):
                    fields[k] += 1
        print("  field census:")
        for k, n in sorted(fields.items()):
            print(f"    {k:<14} present in {n} draw(s)")
        return 0

    if len(args.traces) != 2:
        ap.error("expected one or two traces")
    ref_path, nat_path = args.traces
    ref, ref_counts = load(ref_path)
    nat, nat_counts = load(nat_path)
    # ★ A SINGLE FILE MAY CONTAIN BOTH ARMS: the interpreter's reference lines and the native
    # path's own lines are written to the same trace, tagged `src=ref` / `src=nat`. When that is
    # the case, split the file by the tag and compare the two halves — that is the natural
    # workflow (one run, one file, both arms).
    if ref_path == nat_path and set(ref_counts) | set(nat_counts) >= {"ref", "nat"}:
        # ★ THE SPLIT MUST BE BY THE `src` TAG. Building both sides from the SAME combined dict
        # lets one side's entries overwrite the other's (they share the (frame, draw) key), and the
        # comparison then reports a FALSE PASS — it compares the native lines against themselves.
        by_src = {}
        for (fr, dr, src), f in ref.items():
            by_src.setdefault(src, {})[(fr, dr)] = f
        ref, nat = by_src.get("ref", {}), by_src.get("nat", {})
    print(f"reference: {ref_path}  {len(ref)} record(s) {dict(ref_counts)}")
    print(f"native  : {nat_path}  {len(nat)} record(s) {dict(nat_counts)}")

    # Align by (frame, draw) with the SOURCE stripped: the two arms tag their own source, but
    # the draw they describe is the same draw.
    def keyof(f):
        return (f.get("frame"), f.get("draw"))

    ref_by = {}
    for k, f in ref.items():
        ref_by.setdefault(keyof(f), f)
    nat_by = {}
    for k, f in nat.items():
        nat_by.setdefault(keyof(f), f)

    only_ref = sorted(set(ref_by) - set(nat_by))
    only_nat = sorted(set(nat_by) - set(ref_by))
    common = sorted(set(ref_by) & set(nat_by))

    differing = []
    field_tally = Counter()
    for k in common:
        bad = diff_fields(ref_by[k], nat_by[k], args.tol, skip)
        if bad:
            differing.append((k, bad))
            for b in bad:
                field_tally[b] += 1

    print(f"aligned draws: {len(common)}   reference-only: {len(only_ref)}   native-only: {len(only_nat)}")
    if only_ref:
        print(f"  first reference-only draws: {only_ref[:8]}")
    if only_nat:
        print(f"  first native-only draws:   {only_nat[:8]}")
    if not differing:
        if not only_ref and not only_nat:
            print("RESULT: PASS — every aligned draw's state matches")
            return 0
        print("RESULT: FAIL — the draw SETS differ (see above)")
        return 1

    print(f"RESULT: FAIL — {len(differing)} of {len(common)} aligned draws differ")
    print("  differing fields (count of draws):")
    for k, n in field_tally.most_common():
        print(f"    {k:<24} {n}")
    print(f"  first {args.max_report} differing draw(s):")
    for (fr, dr), bad in differing[:args.max_report]:
        print(f"    frame={fr} draw={dr}: {', '.join(bad)}")
        for b in bad[:4]:
            print(f"        {b:<12} ref={ref_by[(fr, dr)].get(b)}  nat={nat_by[(fr, dr)].get(b)}")
    return 1


if __name__ == "__main__":
    sys.exit(main())
