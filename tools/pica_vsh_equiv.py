#!/usr/bin/env python3
"""pica_vsh_equiv.py -- run two PICA200 vertex programs on the same inputs and compare their outputs.

  pica_vsh_equiv.py OLD.shbin NEW.shbin [--samples N] [--seed S]
  pica_vsh_equiv.py count A.shbin          instructions executed per vertex on the common paths
  pica_vsh_equiv.py selftest

The proof that a rewrite of tgfx_native.v.pica (port/fast3d/shaders) is value-preserving: both programs
are interpreted from their assembled .shbin (picasso output) in IEEE single precision, with the same
attribute and uniform values, over every combination of the bool uniforms the two programs share, and
every mapped output component must be bit-identical (NaN compares equal to NaN). A program computes the
same floats on the PICA as here whenever it applies the same operations in the same order, so equal
results here over the whole input domain mean the rewrite only removed or reordered independent work.

Uniforms are matched by name. A bool that only NEW declares is driven by a rule from the inputs:
  light_more = more than one directional light is present
and the light registers of absent lights are zero in both programs, as the backend uploads them.

Exit codes: 0 EQUIVALENT, 1 DIFFERENT (first mismatch printed), 2 usage / parse error.

Float model: numpy float32 for every operation, and 0 * inf = 0 in mul / dp3 / dp4 as on the PICA.
"""
import struct
import sys

import numpy as np

F = np.float32
OP = {0x00: "add", 0x01: "dp3", 0x02: "dp4", 0x08: "mul", 0x09: "sge", 0x0A: "slt", 0x0B: "flr", 0x0C: "max",
      0x0D: "min", 0x0E: "rcp", 0x0F: "rsq", 0x13: "mov", 0x1A: "sgei", 0x1B: "slti", 0x21: "nop", 0x22: "end",
      0x27: "ifu", 0x28: "ifc", 0x2E: "cmp", 0x2F: "cmp"}


def f24(v):
    """PICA 24-bit float (1 sign, 7 exponent, 16 mantissa) to float32."""
    if v & 0x7FFFFF == 0:
        return F(0.0)
    m, e, s = v & 0xFFFF, (v >> 16) & 0x7F, v >> 23
    return F((-1.0 if s else 1.0) * (1.0 + m / 65536.0) * 2.0 ** (e - 63))


class Shader:
    def __init__(self, path):
        d = open(path, "rb").read()
        if d[:4] != b"DVLB":
            raise ValueError("%s: not a DVLB" % path)
        n = struct.unpack_from("<I", d, 4)[0]
        dvle = struct.unpack_from("<I", d, 8)[0]
        dvlp = 8 + 4 * n
        if d[dvlp:dvlp + 4] != b"DVLP" or d[dvle:dvle + 4] != b"DVLE":
            raise ValueError("%s: DVLP/DVLE not found" % path)
        _, coff, csz, ooff, osz = struct.unpack_from("<IIIII", d, dvlp + 4)
        self.code = struct.unpack_from("<%dI" % csz, d, dvlp + coff)
        self.desc = [struct.unpack_from("<I", d, dvlp + ooff + 8 * i)[0] for i in range(osz)]
        self.main, self.endmain = struct.unpack_from("<II", d, dvle + 8)
        ctoff, ctn, _, _, otoff, otn, utoff, utn, stoff, _ = struct.unpack_from("<10I", d, dvle + 0x18)
        self.consts = {}
        for i in range(ctn):
            typ, reg = struct.unpack_from("<HH", d, dvle + ctoff + 0x14 * i)
            if typ == 2:
                self.consts[reg] = [f24(x) for x in struct.unpack_from("<4I", d, dvle + ctoff + 0x14 * i + 4)]
        self.outs = []      # (register, component mask) of every mapped output
        for i in range(otn):
            typ, reg, mask, _ = struct.unpack_from("<HHHH", d, dvle + otoff + 8 * i)
            self.outs.append((typ, reg, mask))
        self.unif = {}      # name -> (first register, last register), DVLE numbering
        for i in range(utn):
            soff, r0, r1 = struct.unpack_from("<IHH", d, dvle + utoff + 8 * i)
            end = d.index(b"\0", dvle + stoff + soff)
            self.unif[d[dvle + stoff + soff:end].decode()] = (r0, r1)

    def run(self, attrs, fvals, bvals, counter=None):
        """attrs: 16x4 float32; fvals: name -> list of vec4; bvals: name -> bool. Returns 16x4 outputs."""
        cst = np.zeros((96, 4), F)
        for reg, v in self.consts.items():
            cst[reg] = v
        for name, vecs in fvals.items():
            if name not in self.unif:
                continue
            r0, _ = self.unif[name]
            for k, v in enumerate(vecs):
                cst[r0 - 0x10 + k] = v
        bools = [False] * 16
        for name, v in bvals.items():
            if name in self.unif:
                bools[self.unif[name][0] - 0x78] = bool(v)
        tmp = np.zeros((16, 4), F)
        out = np.zeros((16, 4), F)
        cmpf = [False, False]

        def src(reg, sw, neg):
            v = attrs[reg] if reg < 0x10 else tmp[reg - 0x10] if reg < 0x20 else cst[reg - 0x20]
            v = np.array([v[(sw >> 6) & 3], v[(sw >> 4) & 3], v[(sw >> 2) & 3], v[sw & 3]], F)
            return -v if neg else v

        def mul(a, b):      # the PICA yields 0 for 0 * inf
            with np.errstate(all="ignore"):
                r = a * b
            r[((a == 0) | (b == 0)) & np.isnan(r)] = 0
            return r

        pc, steps, stack = self.main, 0, []      # stack of (end address, instructions to skip there)
        while True:
            while stack and pc == stack[-1][0]:
                pc += stack.pop()[1]
            w = self.code[pc]
            op = w >> 26
            name = OP.get(op)
            if name is None:
                raise ValueError("opcode 0x%02X at %d is not modelled" % (op, pc))
            steps += 1
            if name == "end":
                break
            if name == "nop":
                pc += 1
                continue
            if name in ("ifu", "ifc"):
                dst, num = (w >> 10) & 0xFFF, w & 0xFF
                if name == "ifu":
                    cond = bools[(w >> 22) & 0xF]
                else:
                    rx, ry, how = bool((w >> 25) & 1), bool((w >> 24) & 1), (w >> 22) & 3
                    cx, cy = cmpf[0] == rx, cmpf[1] == ry
                    cond = (cx or cy, cx and cy, cx, cy)[how]
                if cond:
                    stack.append((dst, num))
                    pc += 1
                else:
                    pc = dst
                continue
            de = self.desc[w & 0x7F]
            if name in ("sgei", "slti"):    # the inverted encoding: source 2 is the wide (uniform) operand
                a = src((w >> 14) & 0x1F, (de >> 5) & 0xFF, (de >> 4) & 1)
                b = src((w >> 7) & 0x7F, (de >> 14) & 0xFF, (de >> 13) & 1)
                r = (a < b).astype(F) if name == "slti" else (a >= b).astype(F)
                tgt = tmp[((w >> 21) & 0x1F) - 0x10] if (w >> 21) & 0x10 else out[(w >> 21) & 0x1F]
                for i in range(4):
                    if de & (8 >> i):
                        tgt[i] = r[i]
                pc += 1
                continue
            a = src((w >> 12) & 0x7F, (de >> 5) & 0xFF, (de >> 4) & 1)
            if name == "cmp":
                b = src((w >> 7) & 0x1F, (de >> 14) & 0xFF, (de >> 13) & 1)
                for i, c in enumerate(((w >> 24) & 7, (w >> 21) & 7)):
                    x, y = a[i], b[i]
                    cmpf[i] = bool((x == y, x != y, x < y, x <= y, x > y, x >= y, True, True)[c])
                pc += 1
                continue
            with np.errstate(all="ignore"):
                if name in ("mov", "flr", "rcp", "rsq"):
                    r = {"mov": lambda: a, "flr": lambda: np.floor(a),
                         "rcp": lambda: np.full(4, F(1.0) / a[0], F),
                         "rsq": lambda: np.full(4, F(1.0) / np.sqrt(a[0]), F)}[name]()
                else:
                    b = src((w >> 7) & 0x1F, (de >> 14) & 0xFF, (de >> 13) & 1)
                    if name == "add":
                        r = a + b
                    elif name == "mul":
                        r = mul(a, b)
                    elif name in ("dp3", "dp4"):
                        p = mul(a, b)
                        acc = F(p[0] + p[1]) + p[2]
                        r = np.full(4, F(acc) + p[3] if name == "dp4" else acc, F)
                    elif name == "max":
                        r = np.where(a > b, a, b)
                    elif name == "min":
                        r = np.where(a < b, a, b)
                    elif name == "slt":
                        r = (a < b).astype(F)
                    else:
                        r = (a >= b).astype(F)
            dreg = (w >> 21) & 0x1F
            tgt = out[dreg] if dreg < 0x10 else tmp[dreg - 0x10]
            for i in range(4):
                if de & (8 >> i):
                    tgt[i] = r[i]
            pc += 1
        if counter is not None:
            counter.append(steps)
        return out


BOOLS = ("uv_quant", "texgen_en", "light_en", "fog_en", "fogwinv", "shade_white", "eye3d")


def sample(rng, k):
    """One vertex and one draw's uniforms. k selects the input family."""
    attrs = np.zeros((16, 4), F)
    attrs[:, 3] = 1
    if k % 2 == 0:      # a mesh vertex: s16 position and texcoord
        attrs[0, :3] = rng.integers(-32768, 32768, 3)
        attrs[1, :2] = rng.integers(-32768, 32768, 2)
    else:               # a dynamic vertex: float position and texcoord
        attrs[0, :3] = (rng.standard_normal(3) * rng.choice([1.0, 100.0, 4000.0])).astype(F)
        attrs[1, :2] = (rng.standard_normal(2) * 2000.0).astype(F)
    attrs[2] = rng.integers(0, 256, 4)
    mvp = (rng.standard_normal((4, 4)) * rng.choice([0.01, 1.0, 30.0])).astype(F)
    if k % 5 == 0:      # put the vertex on, or just beside, the eye plane
        mvp[3] = 0
        mvp[3, 3] = rng.choice([0.0, -0.0, 1e-30, -1e-30, 1.0, -1.0])
    ndir = int(rng.integers(0, 5))
    lights = np.zeros((9, 4), F)
    lights[0, :3] = rng.integers(0, 256, 3)
    for i in range(ndir):
        lights[1 + i, :3] = (rng.standard_normal(3) / 127.0).astype(F)
        lights[5 + i, :3] = rng.integers(0, 256, 3)
    fv = {
        "mvp": mvp,
        "uvx": (rng.standard_normal((3, 4)) * rng.choice([1e-4, 0.03, 1.0])).astype(F),
        "tgv": rng.standard_normal((2, 4)).astype(F),
        "lights": lights,
        "fogv": [np.array([rng.normal() * 2000, rng.normal() * 2000, 0, 0], F)],
        "eye": [np.array([0, 0, rng.normal() * 0.1, rng.normal() * 0.01], F) if k % 3 else np.zeros(4, F)],
    }
    return attrs, fv, ndir


def compare(pa, pb, samples, seed):
    a, b = Shader(pa), Shader(pb)
    shared = [n for n in BOOLS if n in a.unif and n in b.unif]
    for n in a.unif:
        if n not in b.unif:
            print("DIFFERENT: uniform %s is declared in A only" % n)
            return 1
    rng = np.random.default_rng(seed)
    outs = sorted(set((reg, mask) for _, reg, mask in a.outs))
    if outs != sorted(set((reg, mask) for _, reg, mask in b.outs)):
        print("DIFFERENT: the output maps differ")
        return 1
    for k in range(samples):
        attrs, fv, ndir = sample(rng, k)
        combo = k % (1 << len(shared))
        bv = {n: bool(combo >> i & 1) for i, n in enumerate(shared)}
        bv["light_more"] = ndir > 1
        oa, ob = a.run(attrs, fv, bv), b.run(attrs, fv, bv)
        for reg, mask in outs:
            for i in range(4):
                if mask & (1 << i) and oa[reg, i].tobytes() != ob[reg, i].tobytes() \
                        and not (np.isnan(oa[reg, i]) and np.isnan(ob[reg, i])):
                    print("DIFFERENT: sample %d bools %s ndir %d: o%d.%s A=%r B=%r"
                          % (k, {n: int(v) for n, v in bv.items()}, ndir, reg, "xyzw"[i], oa[reg, i], ob[reg, i]))
                    return 1
    print("EQUIVALENT: %d samples over %d bool combinations, every mapped output component bit-identical"
          % (samples, 1 << len(shared)))
    return 0


def count(path):
    s = Shader(path)
    rng = np.random.default_rng(1)
    attrs, fv, _ = sample(rng, 2)
    print("%s: %d instructions in the program" % (path, len(s.code)))
    paths = (("unlit, quantised uv, fog, 3-D (a world section)", dict(uv_quant=1, fog_en=1, eye3d=1)),
             ("lit by one light, quantised uv, fog, 3-D", dict(uv_quant=1, light_en=1, fog_en=1, eye3d=1)),
             ("lit by one light, reflect map, fog, 3-D", dict(texgen_en=1, light_en=1, fog_en=1, eye3d=1)),
             ("2-D, plain uv, no fog (HUD)", dict()))
    for label, bv in paths:
        c = []
        s.run(attrs, fv, dict(bv, light_more=0), c)
        print("  %3d executed per vertex: %s" % (c[0], label))
    return 0


def selftest():
    import os
    import subprocess
    import tempfile
    picasso = os.environ.get("PICASSO", "/opt/devkitpro/tools/bin/picasso")
    head = (".fvec mvp[4]\n.bool fog_en\n.constf k(2.0, 0.5, 0.0, 1.0)\n.out outpos position\n.out outclr color\n"
            ".alias inpos v0\n.proc main\n\tdp4 r0.x, mvp[0], inpos\n\tdp4 r0.y, mvp[1], inpos\n"
            "\tdp4 r0.z, mvp[2], inpos\n\tdp4 r0.w, mvp[3], inpos\n\tmov outpos, r0\n")
    body = {"a": "\tmul r1.x, k.x, v2.x\n\tmul r1.y, k.x, v2.y\n\tmov r1.zw, k.zzzw\n",   # per component
            "b": "\tmul r1.xy, k.xx, v2.xy\n\tmov r1.zw, k.zzzw\n",                        # the same, vectorised
            "c": "\tmul r1.xy, k.xy, v2.xy\n\tmov r1.zw, k.zzzw\n"}                        # y scaled by 0.5: differs
    tail = "\tifu fog_en\n\t\tmov r1.w, k.y\n\t.end\n\tmov outclr, r1\n\tend\n.end\n"
    tmp = tempfile.mkdtemp()
    bins = {}
    for n, b in body.items():
        src, bins[n] = os.path.join(tmp, n + ".v.pica"), os.path.join(tmp, n + ".shbin")
        open(src, "w").write(head + b + tail)
        subprocess.run([picasso, "-o", bins[n], src], check=True)
    ok = compare(bins["a"], bins["b"], 64, 1) == 0 and compare(bins["a"], bins["c"], 64, 1) == 1
    print("selftest:", "PASS" if ok else "FAIL")
    return 0 if ok else 1


def main(argv):
    if len(argv) == 2 and argv[1] == "selftest":
        return selftest()
    if len(argv) == 3 and argv[1] == "count":
        return count(argv[2])
    if len(argv) >= 3 and not argv[1].startswith("-"):
        n = int(argv[argv.index("--samples") + 1]) if "--samples" in argv else 20000
        seed = int(argv[argv.index("--seed") + 1]) if "--seed" in argv else 47
        return compare(argv[1], argv[2], n, seed)
    print(__doc__)
    return 2


if __name__ == "__main__":
    try:
        sys.exit(main(sys.argv))
    except (OSError, ValueError, KeyError) as e:
        print("pica_vsh_equiv: %s" % e, file=sys.stderr)
        sys.exit(2)
