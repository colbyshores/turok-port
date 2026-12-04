#!/usr/bin/env python3
"""gbi_sites.py — list the SOURCE lines whose GBI commands survive TUROK_GBI_DL=0.

The census (tools/gbi_census.sh) says HOW MANY GBI commands a TU still emits; this says
WHICH SOURCE LINE each one comes from.

The test is EXACT and does not rely on the preprocessor's line markers (which lag): a
gSP*/gDP*/gs* call is emitted in the flag-OFF build iff it is NOT inside a
`#if TUROK_GBI_DL` block. This script tracks the conditional nesting itself, so it names
the sites a reader can go and convert — the ones the census counted.
"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
GAME = ROOT / "src" / "PR" / "tengine"

CALL = re.compile(r"\b(?:g|gs)(?:SP|DP)[A-Za-z0-9_]*\s*\(")
GATE = re.compile(r"^\s*#\s*if\s+(?:defined\s*\(\s*TUROK_GBI_DL\s*\)|!defined\s*\(\s*TUROK_GBI_DL\s*\)|TUROK_GBI_DL\b)")
END = re.compile(r"^\s*#\s*endif")


def gated_lines(path):
    """Return the set of 1-based line numbers inside a `#if TUROK_GBI_DL` block."""
    out = set()
    depth = 0
    with path.open(errors="replace") as fh:
        for n, raw in enumerate(fh, 1):
            line = raw.split("/*", 1)[0]
            if GATE.match(line):
                depth += 1
                continue
            if END.match(line):
                if depth:
                    depth -= 1
                continue
            if depth:
                out.add(n)
    return out


def main():
    files = sorted(GAME.glob("*.c"))
    total = 0
    for path in files:
        if path.name == "coll.c":
            continue
        gated = gated_lines(path)
        with path.open(errors="replace") as fh:
            for n, raw in enumerate(fh, 1):
                if n in gated:
                    continue
                code = raw.split("/*", 1)[0]
                if not CALL.search(code):
                    continue
                text = code.strip()[:100]
                print(f"{path.stem:<14} {n:5d}  {text}")
                total += 1
    print("---")
    print(f"{total} GBI call site(s) outside a TUROK_GBI_DL gate")
    return 0


if __name__ == "__main__":
    sys.exit(main())
