#!/usr/bin/env python3
"""tex_census.py -- distinct textures per level, for HD-tier memory math.

Runs the host binary once per warp with the texture-dump instrument (TUROK_BAKE_DUMP +
TUROK_BAKE_DUMP_RAW, textload.c) under a scripted input, folds each dump into (key, format, w, h,
N64 source bytes, has-alpha), then unions the warps of each level (tools/tex_census_warps.txt maps a
warp id to its cart level index). A texture is counted when the scripted run draws it, so a level's
row is a lower bound on the level's full set; more warps per level cover more of it.

  tools/tex_census.py --bin $TUROK_OUT/turok --frames 600 --fake 7 [--levels 5,9] [--jobs 4]

Output: a markdown table (stdout). Projections per distinct texture at an HD tier, mips included
(256 px: ETC1 43 KB, ETC1A4 85 KB; 512 px: ETC1 171 KB, ETC1A4 341 KB). "mixed" prices a texture that
has any alpha below 255 as ETC1A4 and the rest as ETC1. Tool for dev measurement; not a gate.
"""
import argparse, collections, concurrent.futures, os, shutil, struct, subprocess, sys, tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
KB = {"256_etc1": 43, "256_a4": 85, "512_etc1": 171, "512_a4": 341}
FORMATS = {0: "CI8", 1: "CI4", 2: "RGBA32", 3: "CI4_IA", 4: "MM16"}


def run_warp(binary, warp, frames, fake, work):
    d = os.path.join(work, "w%d" % warp)
    os.makedirs(d, exist_ok=True)
    env = dict(os.environ)
    env.pop("DISPLAY", None)
    env.update(TUROK_CARTDATA=os.path.join(ROOT, "src/PR/cartdata.dat"),
               TUROK_ROM=os.path.join(ROOT, "baserom.us.v12.z64"),
               TUROK_WIN_W="640", TUROK_WIN_H="480", TUROK_FPS="0", TUROK_TICK_FPS="0",
               TUROK_PAK=os.path.join(work, "p%d.pak" % warp), TUROK_WARP=str(warp),
               TUROK_FAKEINPUT=str(fake), TUROK_MAX_FRAMES=str(frames),
               TUROK_BAKE_DUMP=d, TUROK_BAKE_DUMP_RAW="1")
    try:
        subprocess.run([binary], env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=180)
    except subprocess.TimeoutExpired:
        pass
    tex = {}
    for name in os.listdir(d):
        if not name.endswith(".raw"):
            continue
        key = name[:-4]
        raw = os.path.getsize(os.path.join(d, name))
        with open(os.path.join(d, name), "rb") as f:
            fmt, ws, hs = struct.unpack("BBB", f.read(3))
        alpha = False
        try:
            with open(os.path.join(d, key + ".bin"), "rb") as f:
                alpha = any(b != 255 for b in f.read()[3::4])
        except OSError:
            pass
        tex[key] = (fmt, 1 << ws, 1 << hs, raw - 6, alpha)
    shutil.rmtree(d, ignore_errors=True)
    return warp, tex


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--bin", default=os.environ.get("TUROK_BIN", "/tmp/turok_build/turok"))
    ap.add_argument("--frames", type=int, default=600)
    ap.add_argument("--fake", type=int, default=7)
    ap.add_argument("--levels", default="", help="comma list of cart level indices (default all)")
    ap.add_argument("--jobs", type=int, default=4)
    a = ap.parse_args()

    levels_of = collections.defaultdict(set)
    for line in open(os.path.join(ROOT, "tools/tex_census_warps.txt")):
        if line.startswith("#") or not line.strip():
            continue
        w, lv = map(int, line.split())
        if w < 10000:
            levels_of[w].add(lv)
    bylevel = collections.defaultdict(list)
    for w, lvs in sorted(levels_of.items()):
        if len(lvs) == 1:                       # a warp with several destinations picks one at random
            bylevel[next(iter(lvs))].append(w)
    want = {int(x) for x in a.levels.split(",") if x} or set(bylevel)
    work = tempfile.mkdtemp(prefix="tex_census_")
    jobs = [w for lv in sorted(want) for w in bylevel.get(lv, [])]
    results = {}
    with concurrent.futures.ThreadPoolExecutor(a.jobs) as ex:
        for w, tex in ex.map(lambda w: run_warp(a.bin, w, a.frames, a.fake, work), jobs):
            results[w] = tex
    shutil.rmtree(work, ignore_errors=True)

    print("| level | warps | distinct textures | with alpha | N64 source KB | RGBA8 KB | 256 ETC1 (all) MB "
          "| 256 mixed MB | 256 A4 (all) MB | 512 ETC1 (all) MB | 512 mixed MB | 512 A4 (all) MB |")
    print("|---|---|---|---|---|---|---|---|---|---|---|---|")
    dims = collections.Counter()
    for lv in sorted(want):
        tex = {}
        for w in bylevel.get(lv, []):
            tex.update(results.get(w, {}))
        if not tex:
            continue
        n = len(tex)
        na = sum(1 for t in tex.values() if t[4])
        src = sum(t[3] for t in tex.values())
        rgba = sum(t[1] * t[2] * 4 for t in tex.values())
        for t in tex.values():
            dims["%dx%d" % (t[1], t[2])] += 1
        m = lambda e, x: (n * KB[e + "_etc1"] if x == "etc1" else n * KB[e + "_a4"] if x == "a4"
                          else (n - na) * KB[e + "_etc1"] + na * KB[e + "_a4"]) / 1024.0
        print("| %d | %d | %d | %d | %d | %d | %.1f | %.1f | %.1f | %.1f | %.1f | %.1f |" % (
            lv, len(bylevel[lv]), n, na, src // 1024, rgba // 1024,
            m("256", "etc1"), m("256", "mix"), m("256", "a4"), m("512", "etc1"), m("512", "mix"), m("512", "a4")))
    print("\nTexture sizes (distinct textures, summed over levels): " +
          ", ".join("%s %d" % kv for kv in dims.most_common(12)))


if __name__ == "__main__":
    sys.exit(main())
