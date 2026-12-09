#!/usr/bin/env python3
"""pica_cmd_diff.py -- print and compare PICA200 GPU command-list dumps (CMDLIST-GATE).

A dump is the raw little-endian u32 words of the left-eye command list that
`gfx_citro3d.cpp` writes when the 3DS build is made with `CMDDUMP=1` and turok.cfg has
`gpuprobe 1` + `capture_frame N` (file sdmc:/3ds/turok/cmdlist_<N>.log).

Command layout (libctru GPUCMD_Add): word0 = first parameter, word1 = header
  header = reg(bits 0-9) | byte mask (16-19) | extra params (20-27) | consecutive (bit 31)
followed by `extra` more parameter words; the command is padded to an even word count.
With the consecutive bit the k-th parameter goes to reg+k, otherwise every parameter goes to reg.

  pica_cmd_diff.py show  A.log [--draws N]       per-draw table
  pica_cmd_diff.py diff  A.log B.log [--ignore-addr] [--ignore-reg 0x200,...]
  pica_cmd_diff.py data  A.log B.log [--ignore-first]   compare two cmddata_<N>.log files (see below)
  pica_cmd_diff.py selftest

diff exit codes: 0 IDENTICAL (byte-identical words) or EQUIVALENT (see below), 1 DIFFERENT, 2 usage/parse.
  IDENTICAL   the files are byte-identical.
  EQUIVALENT  bytes differ but at every draw trigger the register state, the set of registers written
              since the previous trigger, and every data-port write stream (uniforms, shader, fixed attribs)
              are equal (only the order of unrelated register writes within a draw may differ).
  DIFFERENT   first differing draw + register is printed (state value, or written-set member).
Redundant writes matter: the PICA alpha quirk is provoked by them, so the written-set is compared, not
just the final state.

The list names vertices and textures by address, so the same build also writes cmddata_<N>.log: six u32
per draw (ordinal, first vertex, vertex count, hash of the vertex values, hash of each enabled texture
unit's level-0 image). `data` exits 0 (IDENTICAL) when every record is equal, 1 with the first differing
draw otherwise. A pass needs both `diff` and `data`.

The vertex hash is taken over the ten floats per vertex the shader receives (decoded from the buffer by
the dumped attribute format), so it does not depend on how a build stores them. Two builds that store
vertices in different formats are compared with
  diff --ignore-addr --ignore-reg 0x201,0x22A     (attribute types and first-vertex index; the buffer
                                                    stride 0x205 is among the address registers)
  data --ignore-first                             (the first-vertex index counts in the format's stride)
and pass when `diff` is EQUIVALENT and `data` is IDENTICAL: same draws, same register state and
written-set outside the vertex-fetch registers, same vertex values, same texture images.
"""
import struct
import sys

DRAWARRAYS = 0x22E
DRAWELEMENTS = 0x22F
NUMVERTICES = 0x228
VERTEX_OFFSET = 0x22A
# registers that hold physical addresses / buffer locations; --ignore-addr drops them from the compare
ADDR_REGS = (
    {0x200, 0x11C, 0x11D, 0x227}
    | set(range(0x203, 0x227))           # attribute buffer config + per-buffer offsets/format/count
    | {0x85, 0x86, 0x87, 0x88, 0x89, 0x8A, 0x95, 0x9D}
)

# FIFO-style data ports: every write appends to an internal array (float uniform data, shader program /
# swizzle data, fixed attribute data), so the final register value says nothing; the ordered write list does.
FIFO_REGS = set(range(0x233, 0x236)) | set(range(0x2C1, 0x2C9)) | set(range(0x2CC, 0x2D4)) | set(range(0x2D6, 0x2DE))

# a small name table for readable output; unknown registers print as 0xNNN
NAMES = {
    0x010: "FINALIZE", 0x040: "FACECULLING_CONFIG", 0x041: "VIEWPORT_WIDTH", 0x043: "VIEWPORT_HEIGHT",
    0x04D: "DEPTHMAP_SCALE", 0x04E: "DEPTHMAP_OFFSET", 0x065: "SCISSORTEST_MODE", 0x066: "SCISSORTEST_POS",
    0x067: "SCISSORTEST_DIM", 0x068: "VIEWPORT_XY", 0x06D: "DEPTHMAP_ENABLE",
    0x080: "TEXUNIT_CONFIG", 0x081: "TEXUNIT0_BORDER", 0x082: "TEXUNIT0_DIM", 0x083: "TEXUNIT0_PARAM",
    0x085: "TEXUNIT0_ADDR1", 0x08E: "TEXUNIT0_TYPE",
    0x0C0: "TEXENV0_SOURCE", 0x0C1: "TEXENV0_OPERAND", 0x0C2: "TEXENV0_COMBINER", 0x0C3: "TEXENV0_COLOR",
    0x0C4: "TEXENV0_SCALE", 0x0C8: "TEXENV1_SOURCE", 0x0C9: "TEXENV1_OPERAND", 0x0CA: "TEXENV1_COMBINER",
    0x0CB: "TEXENV1_COLOR", 0x0CC: "TEXENV1_SCALE", 0x0D0: "TEXENV2_SOURCE", 0x0D1: "TEXENV2_OPERAND",
    0x0D2: "TEXENV2_COMBINER", 0x0D3: "TEXENV2_COLOR", 0x0D4: "TEXENV2_SCALE", 0x0D8: "TEXENV3_SOURCE",
    0x0D9: "TEXENV3_OPERAND", 0x0DA: "TEXENV3_COMBINER", 0x0DB: "TEXENV3_COLOR", 0x0DC: "TEXENV3_SCALE",
    0x0E0: "TEXENV_UPDATE_BUFFER", 0x0F0: "TEXENV4_SOURCE", 0x0F1: "TEXENV4_OPERAND", 0x0F2: "TEXENV4_COMBINER",
    0x0F3: "TEXENV4_COLOR", 0x0F4: "TEXENV4_SCALE", 0x0F8: "TEXENV5_SOURCE", 0x0F9: "TEXENV5_OPERAND",
    0x0FA: "TEXENV5_COMBINER", 0x0FB: "TEXENV5_COLOR", 0x0FC: "TEXENV5_SCALE", 0x0FD: "TEXENV_BUFFER_COLOR",
    0x100: "COLOR_OPERATION", 0x101: "BLEND_FUNC", 0x102: "LOGIC_OP", 0x103: "BLEND_COLOR",
    0x104: "FRAGOP_ALPHA_TEST", 0x105: "STENCIL_TEST", 0x106: "STENCIL_OP", 0x110: "FRAMEBUFFER_INVALIDATE",
    0x111: "FRAMEBUFFER_FLUSH", 0x112: "COLORBUFFER_READ", 0x113: "COLORBUFFER_WRITE", 0x114: "DEPTHBUFFER_READ",
    0x115: "DEPTHBUFFER_WRITE", 0x116: "DEPTHBUFFER_FORMAT", 0x117: "COLORBUFFER_FORMAT",
    0x11C: "DEPTHBUFFER_LOC", 0x11D: "COLORBUFFER_LOC", 0x11E: "FRAMEBUFFER_DIM",
    0x200: "ATTRIBBUFFERS_LOC", 0x201: "ATTRIBBUFFERS_FORMAT_LOW", 0x202: "ATTRIBBUFFERS_FORMAT_HIGH",
    0x227: "INDEXBUFFER_CONFIG", 0x228: "NUMVERTICES", 0x229: "GEOSTAGE_CONFIG", 0x22A: "VERTEX_OFFSET",
    0x22E: "DRAWARRAYS", 0x22F: "DRAWELEMENTS", 0x231: "VTX_FUNC", 0x232: "FIXEDATTRIB_INDEX",
    0x233: "FIXEDATTRIB_DATA0",
}


def rname(r):
    return NAMES.get(r, "0x%03X" % r)


def parse(path):
    """Return a list of (word_offset, reg, mask, value) register writes in stream order."""
    data = open(path, "rb").read()
    if len(data) % 4:
        raise ValueError("%s: size %d is not a multiple of 4" % (path, len(data)))
    w = struct.unpack("<%dI" % (len(data) // 4), data)
    out = []
    i = 0
    n = len(w)
    while i + 1 < n:
        p0, h = w[i], w[i + 1]
        reg, mask, extra, inc = h & 0x3FF, (h >> 16) & 0xF, (h >> 20) & 0xFF, h >> 31
        if i + 2 + extra > n:
            raise ValueError("%s: command at word %d overruns the file (extra=%d)" % (path, i, extra))
        for k in range(extra + 1):
            v = p0 if k == 0 else w[i + 1 + k]
            out.append((i, reg + (k if inc else 0), mask, v))
        i += 2 + extra
        if i & 1:
            i += 1          # pad to an even word count
    return out


def merge(old, mask, val):
    """Masked write: mask bit b selects byte b of the register."""
    if old is None:
        old = 0
    for b in range(4):
        if mask & (1 << b):
            sh = 8 * b
            old = (old & ~(0xFF << sh)) | (val & (0xFF << sh))
    return old


def draws(writes):
    """Walk the writes; at each draw trigger snapshot (state, written set, verts, first, trigger-index)."""
    state, written, res = {}, {}, []
    for (off, reg, mask, val) in writes:
        state[reg] = merge(state.get(reg), mask, val)
        written.setdefault(reg, []).append((mask, val))
        if reg in (DRAWARRAYS, DRAWELEMENTS):
            res.append({
                "n": len(res), "word": off, "trig": reg,
                "state": dict(state), "written": written,
                "verts": state.get(NUMVERTICES), "first": state.get(VERTEX_OFFSET),
            })
            written = {}
    return res, written


def cmd_show(path, limit):
    d, tail = draws(parse(path))
    print("%s: %d draws, trailing writes after last draw: %d regs" % (path, len(d), len(tail)))
    print("%5s %8s %-10s %6s %6s %5s  written-set" % ("draw", "word", "trigger", "first", "verts", "nregs"))
    for e in d[:limit] if limit else d:
        regs = sorted(e["written"])
        names = " ".join(rname(r) for r in regs if r not in (DRAWARRAYS, DRAWELEMENTS, NUMVERTICES, VERTEX_OFFSET))
        print("%5d %8d %-10s %6s %6s %5d  %s" % (e["n"], e["word"], rname(e["trig"]),
              e["first"], e["verts"], len(regs), names))
    return 0


def cmd_diff(a, b, ignore):
    if open(a, "rb").read() == open(b, "rb").read():
        print("IDENTICAL: %s == %s (byte-identical)" % (a, b))
        return 0
    da, ta = draws(parse(a))
    db, tb = draws(parse(b))
    print("bytes differ; interpreting: %d draws vs %d draws" % (len(da), len(db)))
    for i in range(min(len(da), len(db))):
        x, y = da[i], db[i]
        sa, sb = x["written"], y["written"]
        for r in sorted(set(sa) | set(sb)):
            if r in ignore:
                continue
            if (r in sa) != (r in sb):
                print("DIFFERENT: draw %d (words %d / %d, first %s verts %s): register %s is written in %s only"
                      % (i, x["word"], y["word"], x["first"], x["verts"], rname(r), "A" if r in sa else "B"))
                return 1
        for r in sorted(set(x["state"]) | set(y["state"])):
            if r in ignore:
                continue
            va, vb = x["state"].get(r), y["state"].get(r)
            if va != vb and r not in FIFO_REGS:
                print("DIFFERENT: draw %d (words %d / %d, first %s verts %s): register %s state A=%s B=%s"
                      % (i, x["word"], y["word"], x["first"], x["verts"], rname(r),
                         "unset" if va is None else "0x%08X" % va, "unset" if vb is None else "0x%08X" % vb))
                return 1
        for r in sorted((set(sa) | set(sb)) & FIFO_REGS):
            if r in ignore:
                continue
            la, lb = sa.get(r, []), sb.get(r, [])
            if la != lb:
                k = next((j for j in range(min(len(la), len(lb))) if la[j] != lb[j]), min(len(la), len(lb)))
                ea = "0x%08X" % la[k][1] if k < len(la) else "end"
                eb = "0x%08X" % lb[k][1] if k < len(lb) else "end"
                print("DIFFERENT: draw %d (words %d / %d, first %s verts %s): data port %s write #%d A=%s B=%s"
                      % (i, x["word"], y["word"], x["first"], x["verts"], rname(r), k, ea, eb))
                return 1
        # same register file and same written-set; also report differing redundant-write COUNT as a note
        ca = {r: len(v) for r, v in sa.items()}
        cb = {r: len(v) for r, v in sb.items()}
        if ca != cb:
            r = next(r for r in sorted(ca) if ca[r] != cb.get(r) and r not in ignore) if any(
                ca[r] != cb.get(r) and r not in ignore for r in ca) else None
            if r is not None:
                print("DIFFERENT: draw %d (words %d / %d): register %s written %d times in A, %d in B"
                      % (i, x["word"], y["word"], rname(r), ca[r], cb.get(r, 0)))
                return 1
    if len(da) != len(db):
        print("DIFFERENT: draw count %d vs %d (first extra draw %d)" % (len(da), len(db), min(len(da), len(db))))
        return 1
    print("EQUIVALENT: %d draws, equal register state and written-set at every trigger (bytes differ)" % len(da))
    return 0


def cmd_data(a, b, ignore_first=False):
    def load(path):
        raw = open(path, "rb").read()
        if len(raw) % 24:
            raise ValueError("%s: not a cmddata file (size %d is not a multiple of 24)" % (path, len(raw)))
        return [struct.unpack_from("<6I", raw, o) for o in range(0, len(raw), 24)]
    ra, rb = load(a), load(b)
    names = ("ordinal", "first vertex", "vertex count", "vertex values", "texture 0", "texture 1")
    cols = [i for i in range(6) if not (ignore_first and i == 1)]
    nbad = 0
    first = None
    for x, y in zip(ra, rb):
        if any(x[i] != y[i] for i in cols):
            nbad += 1
            if first is None:
                first = (x, y)
    if len(ra) != len(rb) or nbad:
        if first:
            x, y = first
            k = next(i for i in cols if x[i] != y[i])
            print("DIFFERENT: %d of %d draws differ; first is draw %d (first %d verts %d): %s A=0x%08X B=0x%08X"
                  % (nbad, min(len(ra), len(rb)), x[0], x[1], x[2], names[k], x[k], y[k]))
        if len(ra) != len(rb):
            print("DIFFERENT: draw count %d vs %d" % (len(ra), len(rb)))
        return 1
    print("IDENTICAL: %d draws, equal vertex values and texture images%s"
          % (len(ra), " (first-vertex index not compared)" if ignore_first else ""))
    return 0


def selftest():
    import os
    import tempfile

    def cmd(reg, vals, mask=0xF, inc=False):
        words = [vals[0], (int(inc) << 31) | (mask << 16) | ((len(vals) - 1) << 20) | reg] + list(vals[1:])
        if len(words) & 1:
            words.append(0)
        return words

    def dump(cmds):
        fd, p = tempfile.mkstemp(suffix=".log")
        with os.fdopen(fd, "wb") as f:
            for c in cmds:
                f.write(struct.pack("<%dI" % len(c), *c))
        return p

    draw = cmd(NUMVERTICES, [6]) + cmd(VERTEX_OFFSET, [0]) + cmd(DRAWARRAYS, [1])
    base = cmd(0xC3, [0x11223344]) + draw + cmd(0xC3, [0x11223344]) + draw
    pert = cmd(0xC3, [0x11223344]) + draw + cmd(0xC3, [0x11323344]) + draw
    redu = cmd(0xC3, [0x11223344]) + draw + draw     # second draw: no re-write of 0xC3
    pa, pb, pc = dump([base]), dump([pert]), dump([redu])
    ok = cmd_diff(pa, pa, set()) == 0 and cmd_diff(pa, pb, set()) == 1 and cmd_diff(pa, pc, set()) == 1
    for p in (pa, pb, pc):
        os.unlink(p)

    def data(recs):
        fd, p = tempfile.mkstemp(suffix=".log")
        with os.fdopen(fd, "wb") as f:
            for r in recs:
                f.write(struct.pack("<6I", *r))
        return p

    good = [(0, 100, 6, 0xAAAA0001, 0xBBBB0001, 0), (1, 106, 12, 0xAAAA0002, 0xBBBB0001, 0)]
    vtx = [good[0], (1, 106, 12, 0xAAAA0003, 0xBBBB0001, 0)]      # one draw's vertex bytes changed
    tex = [(0, 100, 6, 0xAAAA0001, 0xBBBB0002, 0), good[1]]        # one draw's texture image changed
    da, dv, dt, ds = data(good), data(vtx), data(tex), data(good[:1])
    ok = ok and cmd_data(da, da) == 0 and cmd_data(da, dv) == 1 and cmd_data(da, dt) == 1 and cmd_data(da, ds) == 1
    moved = [(0, 400, 6, 0xAAAA0001, 0xBBBB0001, 0), (1, 424, 12, 0xAAAA0002, 0xBBBB0001, 0)]   # other first-vertex units
    dm = data(moved)
    ok = ok and cmd_data(da, dm) == 1 and cmd_data(da, dm, True) == 0 and cmd_data(dm, dv, True) == 1
    for p in (da, dv, dt, ds, dm):
        os.unlink(p)
    print("selftest:", "PASS" if ok else "FAIL")
    return 0 if ok else 1


def main(argv):
    if len(argv) >= 2 and argv[1] == "selftest":
        return selftest()
    if len(argv) >= 3 and argv[1] == "show":
        lim = int(argv[argv.index("--draws") + 1]) if "--draws" in argv else 0
        return cmd_show(argv[2], lim)
    if len(argv) >= 4 and argv[1] == "diff":
        ign = set()
        if "--ignore-addr" in argv:
            ign |= ADDR_REGS
        if "--ignore-reg" in argv:
            ign |= {int(x, 0) for x in argv[argv.index("--ignore-reg") + 1].split(",")}
        return cmd_diff(argv[2], argv[3], ign)
    if len(argv) >= 4 and argv[1] == "data":
        return cmd_data(argv[2], argv[3], "--ignore-first" in argv)
    print(__doc__)
    return 2


if __name__ == "__main__":
    try:
        sys.exit(main(sys.argv))
    except (OSError, ValueError) as e:
        print("pica_cmd_diff: %s" % e, file=sys.stderr)
        sys.exit(2)
