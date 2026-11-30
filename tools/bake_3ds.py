#!/usr/bin/env python3
"""bake_3ds.py — Phase 5b offline bake, TEXTURE half.

What this bakes, and why it is the texture half first
----------------------------------------------------
`docs/gbi-free/findings/phase5b-the-bake-key-cannot-be-the-content-hash-and-the-mesh-blob-
bakes-runtime-light.md` measured two things that decide the design:

  1. the runtime "content hash" (`turokNativeHash`, geometry.c:1920) is computed on the far
     side of the decode it is supposed to skip, so it CANNOT be the bake key;
  2. a mesh blob would bake live scene state (light direction x block rotation, purdy-colors),
     so the mesh half needs a decision, not a tool.

So the key here is an INPUT IDENTITY — FNV-1a 64 over the raw bytes the decoder reads
(`CROMTextureFormat` + the bitmap bytes + the palette bytes). That is also *more*
relocation-stable than the runtime key: RNC decode is a pure function of the compressed
source, so the raw bytes hash identically every time the cart cache re-decompresses a block
at a new address.

The payload is the decoded RGBA8 the runtime would have produced, in exactly the byte order
`turokNativeDecodeTexture` (src/PR/tengine/textload.c:186+) builds — that function's own
comment block documents the mapping this file mirrors:

    palette : TGfxTex byte order is host LE; the cart stores BE16 (turokSwap16)
    CI8     : idx = bitmap[y*w+x]
    CI4     : linear i = y*w+x; byte = bitmap[i>>1]; nibble = (i&1)?low:high
    IA16    : low byte = intensity, high byte = alpha
    32RGBA  : 4 bytes copied verbatim (N64 RGBA32 is [R,G,B,A])
    MM16RGBA: big-endian 16-bit RGBA5551 per texel
    5->8    : (v*255)/31

Usage
-----
  tools/bake_3ds.py --verify                     # walk + key census, no files written
  tools/bake_3ds.py --emit build_3ds_bake/tex    # write tex.idx + tex.bin
  tools/bake_3ds.py --verify --cartdata FILE     # use a cartdata.dat instead of the ROM

Exit: 0 ok, 1 a census/verification failure, 2 setup problem.
"""
import argparse
import json
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import section_census as sc  # noqa: E402  (block walking + RNC, already written and tested)

ROM_PATH = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))),
                        "baserom.us.v12.z64")

CART_ROOT_isTextureSets = 3
CART_ROOT_isLevels = 6
CART_LEVEL_isTextureSet = 5
CART_TEXTURESET_format, CART_TEXTURESET_isBitmaps, CART_TEXTURESET_isPalettes = 0, 1, 2

FMT_CI8_RGBA, FMT_CI4_RGBA, FMT_32_RGBA, FMT_CI4_IA, FMT_MM16RGBA = 0, 1, 2, 3, 4
FMT_NAME = {FMT_CI8_RGBA: "CI8_RGBA", FMT_CI4_RGBA: "CI4_RGBA", FMT_32_RGBA: "32_RGBA",
            FMT_CI4_IA: "CI4_IA", FMT_MM16RGBA: "MM16RGBA"}
# bytes per texel, in 1/2-byte units so CI4 can be represented (0.5 B/texel -> 1 nibble)
FMT_BPP_NUM = {FMT_CI8_RGBA: 1, FMT_CI4_RGBA: 1, FMT_32_RGBA: 4, FMT_CI4_IA: 1,
               FMT_MM16RGBA: 2}  # numerator
FMT_BPP_DEN = {FMT_CI8_RGBA: 1, FMT_CI4_RGBA: 2, FMT_32_RGBA: 1, FMT_CI4_IA: 2,
               FMT_MM16RGBA: 1}  # denominator

FNV_OFFSET = 1469598103934665603
FNV_PRIME = 1099511628211
M64 = (1 << 64) - 1

# Palette blocks are 32 B (16 entries) for the CI4/CI4_IA formats and 512 B (256 entries)
# for CI8 — measured over the retail cart: exactly those two sizes occur, so the palette is
# kept at its natural block length and its whole slice is part of the key.


def fnv1a64(buf, h=FNV_OFFSET):
    for b in buf:
        h = ((h ^ b) * FNV_PRIME) & M64
    return h


def texture_key(fmt, wshift, hshift, n_bitmap, n_palette, bitmap_raw, palette_raw):
    """Input identity: format word + the exact raw bytes the decoder reads.

    Deliberately NOT the runtime content hash (see the module docstring). The length of
    `bitmap_raw` is derivable from (fmt, w, h) and `palette_raw` is 32 B per palette slot, so
    the runtime can recompute this from the pointers it already holds.
    """
    h = fnv1a64(struct.pack(">BBBBBB", fmt, wshift, hshift,
                            n_bitmap & 0xFF, n_palette & 0xFF, 0))
    h = fnv1a64(bitmap_raw, h)
    h = fnv1a64(palette_raw, h)
    return h


def _scale5(v):
    return (v * 255) // 31


def decode_rgba(fmt, w, h, bitmap, palette):
    """Mirror of turokNativeDecodeTexture's switch (textload.c:238-300). Returns RGBA8 bytes."""
    n = w * h
    out = bytearray(n * 4)

    def look(idx):
        # a CI8 index can address up to 256 entries; a malformed/missing palette reads 0
        # rather than faulting (the C reads whatever is there — this is the safer mirror)
        o = 2 * idx
        if o + 1 >= len(palette):
            return 0
        return (palette[o] << 8) | palette[o + 1]

    def put(i, r, g, b, a):
        out[4 * i] = r
        out[4 * i + 1] = g
        out[4 * i + 2] = b
        out[4 * i + 3] = a

    if fmt == FMT_CI8_RGBA:
        for i in range(n):
            pe = look(bitmap[i])
            put(i, _scale5(pe >> 11), _scale5((pe >> 6) & 0x1F), _scale5((pe >> 1) & 0x1F),
                255 if pe & 1 else 0)
    elif fmt in (FMT_CI4_RGBA, FMT_CI4_IA):
        for i in range(n):
            byte = bitmap[i >> 1]
            idx = (byte & 0x0F) if (i & 1) else (byte >> 4)
            pe = look(idx)
            if fmt == FMT_CI4_IA:
                inten = pe & 0xFF
                put(i, inten, inten, inten, pe >> 8)
            else:
                put(i, _scale5(pe >> 11), _scale5((pe >> 6) & 0x1F), _scale5((pe >> 1) & 0x1F),
                    255 if pe & 1 else 0)
    elif fmt == FMT_32_RGBA:
        out[:] = bitmap[:n * 4]
    elif fmt == FMT_MM16RGBA:
        for i in range(n):
            c16 = (bitmap[2 * i] << 8) | bitmap[2 * i + 1]
            put(i, _scale5(c16 >> 11), _scale5((c16 >> 6) & 0x1F), _scale5((c16 >> 1) & 0x1F),
                255 if c16 & 1 else 0)
    else:
        raise ValueError("unknown texture format %d" % fmt)
    return bytes(out)


def bitmap_nbytes(fmt, w, h):
    n = w * h
    num, den = FMT_BPP_NUM[fmt], FMT_BPP_DEN[fmt]
    return (n * num + den - 1) // den


def _decomp(raw):
    """Return (payload, method) for one cart block — RNC-decompressed, or raw when uncompressed."""
    payload, method = sc.rnc_block_at(raw, 0)
    return (payload if payload is not None else raw), method


def texture_set_payloads(blob):
    """Yield (site, index, payload, method) for EVERY block that holds a texture set.

    There are two populations and the second is NOT a subset of the first:

      * ``"global"``    — cart root index 3 (``CART_ROOT_isTextureSets``): all 1033 sets of the
        retail ROM, which is all this tool used to walk;
      * ``"level:<n>"`` — the single texture set each LEVEL block embeds at child index 5
        (``CART_LEVEL_isTextureSet``). 37 of the 51 levels carry one, and five of their
        decoded records are keys the global population does not contain — the runtime decodes
        them, so a bake that skips them reports them as misses.
        See docs/gbi-free/findings/phase5b-the-levels-embed-their-own-texture-sets.md.
    """
    root_cnt, root_offs = sc.iset_header(blob)
    if root_cnt != 11:
        raise sc.RncError("root blockCount %d != 11" % root_cnt)

    base = root_offs[CART_ROOT_isTextureSets]
    n_sets, offs = sc.iset_header(blob[base:root_offs[CART_ROOT_isTextureSets + 1]])
    for si in range(n_sets):
        payload, method = _decomp(blob[base + offs[si]: base + offs[si + 1]])
        yield "global", si, payload, method

    lvl_base = root_offs[CART_ROOT_isLevels]
    n_lvl, lvl_offs = sc.iset_header(blob[lvl_base:root_offs[CART_ROOT_isLevels + 1]])
    for li in range(n_lvl):
        level, _ = _decomp(blob[lvl_base + lvl_offs[li]: lvl_base + lvl_offs[li + 1]])
        try:
            cnt, o = sc.iset_header(level)
        except Exception:
            continue
        if cnt <= CART_LEVEL_isTextureSet:
            continue
        payload, method = _decomp(level[o[CART_LEVEL_isTextureSet]: o[CART_LEVEL_isTextureSet + 1]])
        yield "level:%d" % li, li, payload, method


def walk_texture_sets(blob):
    """Yield one dict per (texture set, bitmap, palette) triple — the unit the runtime decodes.

    Sets are RNC blocks at cart root index 3 plus the set each level embeds at child index 5
    (``texture_set_payloads``); within a set, blocks are format / isBitmaps / isPalettes
    (cartdir.h:83-87).
    """
    for site, si, s, method in texture_set_payloads(blob):
        cnt, o = sc.iset_header(s)
        if cnt < 3:
            continue
        f = s[o[CART_TEXTURESET_format]: o[CART_TEXTURESET_format] + 6]
        fmt, playback, wshift, hshift, effect, effectmode = f[0], f[1], f[2], f[3], f[4], f[5]
        w, h = 1 << wshift, 1 << hshift

        braw = s[o[CART_TEXTURESET_isBitmaps]: o[CART_TEXTURESET_isBitmaps + 1]]
        n_bmp, bo = sc.iset_header(braw)
        praw = s[o[CART_TEXTURESET_isPalettes]:]
        n_pal, po = sc.iset_header(praw) if len(praw) >= 8 else (0, [0])

        if fmt not in FMT_NAME:
            continue
        want = bitmap_nbytes(fmt, w, h)

        for bi in range(n_bmp):
            bitmap = braw[bo[bi]: bo[bi + 1]]
            # the C decoder reads exactly n*bpp bytes; a short block is a decode bug upstream
            if len(bitmap) < want:
                yield {"site": site, "set": si,
                       "error": "short bitmap %d < %d" % (len(bitmap), want),
                       "fmt": fmt}
                continue
            bitmap = bitmap[:want]
            pal_range = range(n_pal) if n_pal else [0]
            for pi in pal_range:
                palette = praw[po[pi]: po[pi + 1]] if n_pal else b""
                if n_pal and len(palette) < 32:
                    yield {"site": site, "error": "short palette %d" % len(palette), "fmt": fmt}
                    continue
                yield {
                    "site": site, "set": si, "method": method,
                    "fmt": fmt, "fmt_name": FMT_NAME[fmt],
                    "w": w, "h": h, "wshift": wshift, "hshift": hshift,
                    "nBitmap": bi, "nPalette": (pi if n_pal else 0),
                    "bitmap": bitmap, "palette": palette,
                    "key": texture_key(fmt, wshift, hshift, bi, (pi if n_pal else 0),
                                       bitmap, palette),
                }


def verify(blob):
    seen = {}       # key -> (fmt, w, h, payload_sha) to catch a key collision
    per_fmt = {}
    per_site = {}
    errors = []
    pairs = 0
    raw_bytes = 0
    decoded_bytes = 0
    unique_decoded = 0

    for rec in walk_texture_sets(blob):
        if "error" in rec:
            errors.append("set %d: %s" % (rec["set"], rec["error"]))
            continue
        pairs += 1
        st_site = per_site.setdefault(rec["site"], {"pairs": 0, "unique": 0})
        st_site["pairs"] += 1
        rgba = decode_rgba(rec["fmt"], rec["w"], rec["h"], rec["bitmap"], rec["palette"])
        exp = rec["w"] * rec["h"] * 4
        if len(rgba) != exp:
            errors.append("set %d decoded %d != %d" % (rec["set"], len(rgba), exp))
            continue
        raw_bytes += len(rec["bitmap"]) + len(rec["palette"])
        decoded_bytes += len(rgba)
        st = per_fmt.setdefault(rec["fmt_name"], {"pairs": 0, "decoded": 0})
        st["pairs"] += 1
        st["decoded"] += len(rgba)
        prev = seen.get(rec["key"])
        if prev is None:
            seen[rec["key"]] = rgba
            st_site["unique"] += 1
            unique_decoded += len(rgba)
        elif prev != rgba:
            errors.append("KEY COLLISION at set %d bitmap %d" % (rec["set"], rec["nBitmap"]))

    # determinism: the same blob must produce the same key sequence
    keys2 = [r["key"] for r in walk_texture_sets(blob) if "error" not in r]
    keys1 = [r["key"] for r in walk_texture_sets(blob) if "error" not in r]
    if keys1 != keys2:
        errors.append("non-deterministic key sequence")

    return {
        "pairs": pairs,
        "unique_keys": len(seen),
        "errors": errors,
        "raw_bytes": raw_bytes,
        "decoded_bytes": decoded_bytes,
        "unique_decoded_bytes": unique_decoded,
        "per_fmt": per_fmt,
        "per_site": per_site,
    }


def emit(blob, out_prefix):
    idx_path = out_prefix + ".idx"
    bin_path = out_prefix + ".bin"
    written = {}
    records = []
    offset = 0
    with open(bin_path, "wb") as fb:
        for rec in walk_texture_sets(blob):
            if "error" in rec:
                raise SystemExit("bake failed: set %d: %s" % (rec["set"], rec["error"]))
            if rec["key"] in written:
                records.append(dict(written[rec["key"]]))
                continue
            rgba = decode_rgba(rec["fmt"], rec["w"], rec["h"], rec["bitmap"], rec["palette"])
            fb.write(rgba)
            row = {"key": "0x%016x" % rec["key"], "fmt": rec["fmt"], "w": rec["w"],
                   "h": rec["h"], "off": offset, "len": len(rgba)}
            written[rec["key"]] = row
            records.append(dict(row))
            offset += len(rgba)
    with open(idx_path, "w") as fi:
        fi.write("# turok 3ds texture bake — key is FNV-1a 64 over the RAW decoder inputs\n")
        fi.write("# key\tfmt\tw\th\toff\tlen\n")
        for r in records:
            fi.write("%s\t%d\t%d\t%d\t%d\t%d\n" % (r["key"], r["fmt"], r["w"], r["h"],
                                                   r["off"], r["len"]))
    return idx_path, bin_path, len(written), offset


def main(argv):
    ap = argparse.ArgumentParser()
    ap.add_argument("--verify", action="store_true")
    ap.add_argument("--emit", metavar="PREFIX")
    ap.add_argument("--rom", default=ROM_PATH)
    ap.add_argument("--cartdata")
    ap.add_argument("--json")
    a = ap.parse_args(argv)

    if not a.verify and not a.emit:
        ap.error("one of --verify / --emit is required")
    if a.cartdata:
        blob, src = open(a.cartdata, "rb").read(), a.cartdata
    else:
        if not os.path.exists(a.rom):
            print("no ROM at %s (pass --rom or --cartdata)" % a.rom, file=sys.stderr)
            return 2
        blob, src = sc.load_cart_blob("rom", a.rom)

    rep = verify(blob)
    rep["source"] = src
    print("source            : %s (%d B)" % (src, len(blob)))
    print("texture pairs     : %d" % rep["pairs"])
    print("unique keys       : %d" % rep["unique_keys"])
    print("raw input bytes   : %d" % rep["raw_bytes"])
    print("decoded RGBA8     : %d (%.2f MiB)" % (rep["decoded_bytes"],
                                                rep["decoded_bytes"] / (1 << 20)))
    print("deduped RGBA8     : %d (%.2f MiB)" % (rep["unique_decoded_bytes"],
                                                rep["unique_decoded_bytes"] / (1 << 20)))
    for name in sorted(rep["per_fmt"]):
        st = rep["per_fmt"][name]
        print("  %-9s %5d pairs %8d B" % (name, st["pairs"], st["decoded"]))
    for name in sorted(rep["per_site"]):
        st = rep["per_site"][name]
        print("  site %-12s %5d pairs %5d new keys" % (name, st["pairs"], st["unique"]))
    print("errors            : %d" % len(rep["errors"]))
    for e in rep["errors"][:10]:
        print("  ! %s" % e)

    if a.json:
        with open(a.json, "w") as f:
            json.dump(rep, f, indent=1)

    if a.emit:
        if rep["errors"]:
            print("refusing to emit with census errors", file=sys.stderr)
            return 1
        idx, bn, n, total = emit(blob, a.emit)
        print("emitted           : %s (%d unique), %s (%.2f MiB)"
              % (idx, n, bn, total / (1 << 20)))

    return 1 if rep["errors"] else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
