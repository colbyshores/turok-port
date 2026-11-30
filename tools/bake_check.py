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
    # 3. compare   (or: tools/bake_gate.sh — bake + dump + compare in one command)
    python3 tools/bake_check.py /tmp/bakedump /tmp/texbake

    MESH HALF (`--mesh`): the same three steps with `--emit-mesh`, `TUROK_BAKE_MESH_DUMP=<dir>`
    (writes `<key>.mesh` = the vertex array followed by the index array) and `--mesh`: the
    compare masks the three shade bytes of every vertex (offset 12..14) because the PRELIT
    light bake overwrites them at load time while the bake payload is deliberately unlit
    (findings/phase5b-the-mesh-blob-keeps-shade-at-load-time.md). Everything else — key
    coverage, index bytes, the six s16 fields, `cn[3]` — must be byte-identical.

    ★ THE DUMP RUN MUST LEAVE THE BAKE OFF. The instruments in textload.c / geometry.c dump
    the bytes the runtime produced; with the lookup armed they would dump the bake's own
    payload and the compare would be a tautology.

    Exit 0 = every dumped texture is in the bake and byte-identical. Exit 1 = a byte mismatch,
    or a dumped key the bake cannot account for.

    ★ A `not-in-bake` key fails the gate, and `--allow-missing` is the only way past it. This
    used to be a WARN with exit 0, which is why the 3-key level-embedded coverage gap sat in
    the report for three turns as a mystery instead of as a failure (see findings/
    phase5b-the-levels-embed-their-own-texture-sets.md): the box's sentence is "must match the
    PC runtime path byte for byte", and a texture the bake cannot serve does not match it.
    Pass `--allow-missing` only when deliberately dumping a population the bake does not claim
    to cover (e.g. a partial `--cartdata` bake).

    ★ An EMPTY dump is a failure too. "dumped 0 / matched 0" is not a pass — it means the
    instrument never fired (no `TUROK_NATIVE=all`, or `TUROK_BAKE_DUMP` unset, or the run died
    before the first texture), and comparing nothing must not read as comparing everything.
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


def load_mesh_index(prefix):
    idx = {}
    with open(prefix + ".idx") as f:
        for line in f:
            if line.startswith("#") or not line.strip():
                continue
            key, nv, ni, off, vlen, ilen = line.split()
            idx[int(key, 16)] = (int(nv), int(ni), int(off), int(vlen), int(ilen))
    return idx


def mesh_masked_equal(a, b, nv):
    """Equal on everything except the three shade bytes of each 16-B vertex.

    `Vtx_t.v.cn[0..2]` is what the load-time light bake writes; the bake is unlit on purpose,
    so those three bytes differ on exactly the PRELIT sections the bake exists to help. `cn[3]`
    (the alpha/`a` byte) and the six s16 fields are NOT masked.
    """
    n = 16 * nv
    if a[n:] != b[n:]:
        return False
    for o in range(0, n, 16):
        if a[o:o + 12] != b[o:o + 12]:
            return False
        if a[o + 15] != b[o + 15]:
            return False
    return True


def check_mesh(dumpdir, prefix):
    idx = load_mesh_index(prefix)
    with open(prefix + ".bin", "rb") as f:
        blob = f.read()

    ok = bad = unknown = 0
    problems = []
    ndump = 0
    nsections = 0
    for name in sorted(os.listdir(dumpdir)):
        if not name.endswith(".mesh"):
            continue
        ndump += 1
        key = int(name.split(".")[0], 16)
        with open(os.path.join(dumpdir, name), "rb") as f:
            data = f.read()
        rec = idx.get(key)
        if rec is None:
            unknown += 1
            problems.append("NOT-IN-BAKE %s (%d B) — the runtime built a section the bake walk "
                            "never emits" % (name, len(data)))
            continue
        nv, ni, off, vlen, ilen = rec
        if len(data) != vlen + ilen:
            bad += 1
            problems.append("LEN %s: dump %d != bake %d (nv %d ni %d)"
                            % (name, len(data), vlen + ilen, nv, ni))
            continue
        if mesh_masked_equal(data, blob[off:off + vlen + ilen], nv):
            ok += 1
            nsections += 1
        else:
            bad += 1
            problems.append("BYTES %s (nv %d ni %d)" % (name, nv, ni))

    print("dumped %d  matched %d  mismatch %d  not-in-bake %d  (shade bytes cn[0..2] masked)"
          % (ok + bad + unknown, ok, bad, unknown))
    for p in problems[:20]:
        print("  ! " + p)
    if len(problems) > 20:
        print("  ... %d more" % (len(problems) - 20))
    if ndump == 0:
        print("FAIL: nothing was dumped from %s — the instrument did not fire (needs "
              "TUROK_NATIVE with S1 and TUROK_BAKE_MESH_DUMP=<dir> in the run)" % dumpdir)
        return 1
    if bad:
        print("FAIL: the bake does not reproduce the runtime's section meshes")
        return 1
    if unknown:
        print("FAIL: %d section mesh(es) the runtime built are absent from the bake (a coverage "
              "gap, not a rounding difference)" % unknown)
        return 1
    print("PASS: %d section meshes byte-identical outside the load-time shade" % nsections)
    return 0


def main(argv):
    allow_missing = False
    mesh = False
    args = []
    for a in argv:
        if a == "--allow-missing":
            allow_missing = True
        elif a == "--mesh":
            mesh = True
        elif a in ("-h", "--help"):
            print(__doc__)
            return 2
        else:
            args.append(a)
    if len(args) < 1:
        print(__doc__)
        return 2
    dumpdir = args[0]
    prefix = args[1] if len(args) > 1 else ("/tmp/meshbake" if mesh else "/tmp/texbake")

    if mesh:
        return check_mesh(dumpdir, prefix)

    idx = load_index(prefix)
    with open(prefix + ".bin", "rb") as f:
        blob = f.read()

    ok = bad = unknown = 0
    problems = []
    ndump = 0
    formats = set()
    for name in sorted(os.listdir(dumpdir)):
        if not name.endswith(".bin"):
            continue
        ndump += 1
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
    if ndump == 0:
        print("FAIL: nothing was dumped from %s — the instrument did not fire (needs "
              "TUROK_NATIVE=all and TUROK_BAKE_DUMP=<dir> in the run), so nothing was compared"
              % dumpdir)
        return 1
    if bad:
        print("FAIL: the bake does not reproduce the runtime's bytes")
        return 1
    if unknown:
        if allow_missing:
            print("WARN: %d dumped texture(s) are not in the bake — allowed by --allow-missing"
                  % unknown)
            return 0
        print("FAIL: %d texture(s) the runtime decoded are absent from the bake, which means "
              "the bake's walk does not cover them (a coverage gap, not a rounding difference)"
              % unknown)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
