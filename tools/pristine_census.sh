#!/usr/bin/env bash
# pristine_census.sh -- count comment debt per file and ratchet it against a budget.
#
#   tools/pristine_census.sh             print the census, exit 1 if any file exceeds the budget
#   tools/pristine_census.sh --summary   group totals only
#   tools/pristine_census.sh --update    lower tools/pristine_budget.txt to the current numbers
#                                        (never raises a number; a new file's budget is 0)
#
# Scope: tracked .c .cpp .h .inc .pica files under port/ (minus the vendored glad) and
# src/PR/tengine/. Per file it prints:
#   lines      total lines              comment    lines that are comment text (information only)
#   markers    lines matching MARKER_RE (iteration numbers, phase tags, stars, history words)
#   getenv     getenv( call sites       keys       settings turokConfigSave writes to turok.cfg
#   gfxpc      references to the deleted gfx_pc / gfx_cc.cpp
#   fileline   file.c:NNN references
# markers, getenv, keys, gfxpc and fileline are budgeted; lines and comment are not.
# Convention behind the numbers: docs/CODE_CONVENTIONS.md.
set -u
cd "$(dirname "$0")/.."
MODE=check
case "${1:-}" in
	"") ;;
	--summary) MODE=summary ;;
	--update) MODE=update ;;
	*) echo "usage: $0 [--summary|--update]" >&2; exit 2 ;;
esac
exec python3 -I - "$MODE" tools/pristine_budget.txt <<'PYEOF'
import re, subprocess, sys

mode, budget_path = sys.argv[1], sys.argv[2]
MARKER_RE = re.compile(r"iter [0-9]+|3DS-[0-9]|★|PD failure|GBI-free")
GFXPC_RE = re.compile(r"gfx_pc|gfx_cc\.cpp")
FILELINE_RE = re.compile(r"[A-Za-z_0-9]+\.(?:c|cpp|h|inc):[0-9]+")
GETENV_RE = re.compile(r"getenv\(")
KEYS = ("markers", "getenv", "keys", "gfxpc", "fileline")
EXT = (".c", ".cpp", ".h", ".inc", ".pica")

def tracked():
    out = subprocess.run(["git", "ls-files", "port", "src/PR/tengine"],
                         capture_output=True, text=True, check=True).stdout.split("\n")
    return sorted(f for f in out if f.endswith(EXT) and not f.startswith("port/fast3d/glad/"))

def comment_lines(text, pica):
    """Lines that hold only comment text: // or ; lines and the body of block comments."""
    n, inblock = 0, False
    for line in text.split("\n"):
        s = line.strip()
        if inblock:
            n += 1
            if "*/" in s:
                inblock = False
            continue
        if s.startswith("//") or (pica and s.startswith(";")):
            n += 1
        elif s.startswith("/*"):
            n += 1
            inblock = "*/" not in s
    return n

def config_keys(text):
    """Settings written by turokConfigSave: fprintf(f, "<key> ...") calls that are not comments."""
    m = re.search(r"^void turokConfigSave\(void\)\s*\{(.*?)^\}", text, re.S | re.M)
    if not m:
        return 0
    return len(re.findall(r'fprintf\(f, "(?!#)', m.group(1)))

def census():
    rows = {}
    for f in tracked():
        text = open(f, encoding="utf-8", errors="replace").read()
        lines = text.split("\n")
        rows[f] = {
            "lines": len(lines) - (lines[-1] == ""),
            "comment": comment_lines(text, f.endswith(".pica")),
            "markers": sum(1 for l in lines if MARKER_RE.search(l)),
            "getenv": len(GETENV_RE.findall(text)),
            "keys": config_keys(text) if f == "port/src/config.c" else 0,
            "gfxpc": len(GFXPC_RE.findall(text)),
            "fileline": len(FILELINE_RE.findall(text)),
        }
    return rows

def group(f):
    if f.startswith("src/PR/tengine/"): return "engine (src/PR/tengine)"
    if f.startswith("port/src/gu/"):    return "port/src/gu"
    for g in ("port/src", "port/include", "port/fast3d", "port/3ds", "port/tools"):
        if f.startswith(g + "/"): return g
    return "port (other)"

def read_budget():
    b = {}
    try:
        for l in open(budget_path):
            p = l.split()
            if len(p) == 6 and not l.startswith("#"):
                b[p[0]] = dict(zip(KEYS, map(int, p[1:])))
    except FileNotFoundError:
        pass
    return b

rows = census()

if mode == "update":
    old = read_budget()
    new = {}
    for f, r in rows.items():
        cur = {k: r[k] for k in KEYS}
        prev = old.get(f)
        if prev:  # ratchet down only
            cur = {k: min(cur[k], prev[k]) for k in KEYS}
        elif old:  # a file with no row has budget 0 in every column
            cur = {k: 0 for k in KEYS}
        if any(cur.values()):
            new[f] = cur
    with open(budget_path, "w") as fh:
        fh.write("# pristine_census.sh budget: per-file ceilings, lowered only by --update.\n")
        fh.write("# file " + " ".join(KEYS) + "   (a file with no row has a budget of 0)\n")
        for f in sorted(new):
            fh.write(f + " " + " ".join(str(new[f][k]) for k in KEYS) + "\n")
    print("budget updated: %d files with debt" % len(new))
    sys.exit(0)

groups = {}
for f, r in rows.items():
    g = groups.setdefault(group(f), dict.fromkeys(("files", "lines", "comment") + KEYS, 0))
    g["files"] += 1
    for k in ("lines", "comment") + KEYS:
        g[k] += r[k]

if mode != "summary":
    print("%-44s %6s %6s %5s %5s %4s %5s %5s" % ("file", "lines", "cmt", "mark", "genv", "keys", "gfxpc", "f.c:N"))
    for f, r in rows.items():
        print("%-44s %6d %6d %5d %5d %4d %5d %5d" % (f, r["lines"], r["comment"], r["markers"],
              r["getenv"], r["keys"], r["gfxpc"], r["fileline"]))
    print()
print("%-26s %5s %7s %6s %5s %5s %4s %5s %5s" % ("group", "files", "lines", "cmt", "mark", "genv", "keys", "gfxpc", "f.c:N"))
tot = dict.fromkeys(("files", "lines", "comment") + KEYS, 0)
for name in sorted(groups):
    g = groups[name]
    print("%-26s %5d %7d %6d %5d %5d %4d %5d %5d" % (name, g["files"], g["lines"], g["comment"],
          g["markers"], g["getenv"], g["keys"], g["gfxpc"], g["fileline"]))
    for k in tot: tot[k] += g[k]
print("%-26s %5d %7d %6d %5d %5d %4d %5d %5d" % ("TOTAL", tot["files"], tot["lines"], tot["comment"],
      tot["markers"], tot["getenv"], tot["keys"], tot["gfxpc"], tot["fileline"]))

budget = read_budget()
over = []
for f, r in rows.items():
    b = budget.get(f, dict.fromkeys(KEYS, 0))
    for k in KEYS:
        if r[k] > b[k]:
            over.append("%s: %s %d > budget %d" % (f, k, r[k], b[k]))
print()
if over:
    print("OVER BUDGET (%d)" % len(over))
    print("\n".join(over))
    sys.exit(1)
print("WITHIN BUDGET")
PYEOF
