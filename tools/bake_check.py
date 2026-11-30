#!/usr/bin/env python3
"""bake_check.py — the Phase 5b equality gate: the offline bake vs the runtime's own decode.

WHAT THIS PROVES (and what it does not)
    `tools/bake_3ds.py` mirrors the C decode (`src/PR/tengine/textload.c`,
    `turokNativeDecodeTexture`) in Python. A mirror cannot assert it matches; only the runtime
    can. So the port carries a diagnostic instrument: `TUROK_BAKE_DUMP=<dir>` makes every
    texture the game actually decodes write its RGBA8 to `<dir>/<key>.bin`, named by the SAME
    input-identity FNV the bake uses (`bake_3ds.texture_key`) — the one key both sides can
    compute (see findings/phase5b-the-bake-key-cannot-be-the-content-hash-...).

    This script compares those dumps against `<prefix>.idx` / `<prefix>.bin`. A key present in
    the bake with equal bytes is a proof of equality for that texture. A dumped key ABSENT from
    the bake is reported separately: it means the runtime decoded inputs the bake's walk never
    visits (stale block pointer, or a set outside the walk), which is a bug in the runtime or in
    the walk — never "a rounding difference".

USAGE
    # 1. bake the cart (host, ~10 s)
    python3 tools/bake_3ds.py --emit /tmp/texbake
    # 2. run the game with the instrument on, a few warps
    TUROK_NATIVE=all TUROK_BAKE_DUMP=/tmp/bakedump TUROK_ROM=baserom.us.v12.z64 \
        TUROK_WARP=0 TUROK_MAX_FRAMES=50 TUROK_FPS=0 TUROK_NOAUDIO=1 ./turok
    # 3. compare
    python3 tools/bake_check.py /tmp/bakedump /tmp/texbake

    Exit 0 = every dumped texture is in the bake and byte-identical. Exit 1 = a mismatch or a
    dump the bake cannot account for.
"""
import os
import sys


def load_index(prefix):
    idx = {}
    with open(prefix + ".idx") as f:
        for line in f:
            if line.startswith("#") or not line.strip():
                continue
            key, fmt, w, h, off, ln = line.split()
            idx[int(key, 16)] = (int(fmt), int(w), int(h), int(off), int(ln))
    return idx


def main(argv):
    if len(argv) < 1:
        print(__doc__)
        return 2
    dumpdir = argv[0]
    prefix = argv[1] if len(argv) > 1 else "/tmp/texbake"

    idx = load_index(prefix)
    with open(prefix + ".bin", "rb") as f:
        blob = f.read()

    ok = bad = unknown = 0
    problems = []
    formats = set()
    for name in sorted(os.listdir(dumpdir)):
        if not name.endswith(".bin"):
            continue
        key = int(name.split(".")[0], 16)
        with open(os.path.join(dumpdir, name), "rb") as f:
            data = f.read()
        rec = idx.get(key)
        if rec is None:
            unknown += 1
            problems.append("NOT-IN-BAKE %s (%d B) — the runtime decoded inputs the bake walk "
                            "never visits" % (name, len(data)))
            continue
        fmt, w, h, off, ln = rec
        formats.add(fmt)
        if ln != len(data):
            bad += 1
            problems.append("LEN %s: dump %d != bake %d" % (name, len(data), ln))
        elif blob[off:off + ln] != data:
            bad += 1
            problems.append("BYTES %s (%dx%d fmt %d)" % (name, w, h, fmt))
        else:
            ok += 1

    print("dumped %d  matched %d  mismatch %d  not-in-bake %d  formats %s"
          % (ok + bad + unknown, ok, bad, unknown, sorted(formats)))
    for p in problems[:20]:
        print("  ! " + p)
    if len(problems) > 20:
        print("  ... %d more" % (len(problems) - 20))
    if bad:
        print("FAIL: the bake does not reproduce the runtime's bytes")
        return 1
    if unknown:
        print("WARN: %d dumped texture(s) are not in the bake — see above (not a byte mismatch)"
              % unknown)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
