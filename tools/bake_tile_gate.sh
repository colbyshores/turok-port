#!/bin/bash
# bake_tile_gate.sh — Phase 5b wiring step 5: the bake's TILE ORDER vs the SHIPPED C, as ONE command.
#
# The pre-swizzled payload is copied into `C3D_TexInit`'s allocation with a bare memcpy
# (port/src/tgfx_c3d.c:829-860), so the tile order baked by `tools/bake_3ds.py --emit-swz` is the
# order the PICA reads. That order exists twice: as C (`port/include/tgfx_pica_tile.h`, which the
# 3DS backend now includes rather than owning a copy) and as a Python port. Every other check either
# side has — payload length, un-tile-and-compare — is tautological here, because a wrong order
# round-trips through its own inverse and un-tiles with the same wrong order.
#
# So this gate compiles THE SHIPPED C and compares it, byte for byte, against the tool's own tiler,
# on two synthetic images: a power-of-two one (no padding) and a non-POT one (24x40 -> 32x64, so the
# edge-replication pad rule and the block walk both get exercised), in both tiers (RGBA8/ABGR and
# RGB565/RGBA4). A mismatch means the bake would scramble every texture.
#
# What it does NOT prove (same caveat as tools/bake_swz_gate.sh, stated so a green line is not read
# as more than it is): that the PICA silicon agrees with this order. That is warranted by the
# Fast3D route, which has uploaded through `swizzleTexture`/this order on real hardware for every
# shipped build — this gate is the missing link between the TOOL and that already-verified C.
#
#   tools/bake_tile_gate.sh            # compile + compare (~2 s)
#
# Environment:
#   BAKE_TILE_DIR   work dir        [default /tmp/bake_tile_gate]
#   CC              host C compiler [default cc]
set -u

ROOT=$(cd "$(dirname "$0")/.." && pwd)
WORK=${BAKE_TILE_DIR:-/tmp/bake_tile_gate}
CC=${CC:-cc}

fail() { echo "bake_tile_gate: $*" >&2; exit 2; }
mkdir -p "$WORK" || fail "cannot create $WORK"

# ── the C side: the header the 3DS backend actually includes, plus a driver ────────────────────
cat > "$WORK/c_side.c" <<'CEOF'
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "tgfx_pica_tile.h"

/* The synthetic image, in the one orientation both sides use: one u32 per texel with R in the LOW
 * byte (textload.c's contract). Term for term the Python `_synth` below — the constants are the
 * identity of the test image, so changing one here without changing it there fails the gate, which
 * is the correct outcome. */
static void synth(uint32_t *px, uint32_t w, uint32_t h, int opaque)
{
    for (uint32_t y = 0; y < h; y++)
        for (uint32_t x = 0; x < w; x++) {
            uint32_t r = (x * 37u + y * 91u + 13u) & 0xFFu;
            uint32_t g = (x * 211u + y * 17u + 71u) & 0xFFu;
            uint32_t b = (x * 5u + y * 29u + 199u) & 0xFFu;
            uint32_t a = opaque ? 0xFFu : ((x * 13u + y * 53u + 7u) & 0xFFu);
            px[y * w + x] = r | (g << 8) | (b << 16) | (a << 24);
        }
}

/* One case: tile both tiers, prove the inverse is a bijection, write the payloads. */
static int one(const char *tag, uint32_t w, uint32_t h, int opaque)
{
    uint32_t pw = c3d_next_pot(w), ph = c3d_next_pot(h);
    uint32_t *src = malloc((size_t) w * h * 4);
    uint32_t *tiled = malloc((size_t) pw * ph * 4);
    uint32_t *back = malloc((size_t) pw * ph * 4);
    uint16_t *t16 = malloc((size_t) pw * ph * 2);
    if (!src || !tiled || !back || !t16) { fprintf(stderr, "oom\n"); return 1; }
    synth(src, w, h, opaque);
    c3d_tile_rgba8(src, tiled, w, h, pw, ph);
    c3d_tile16(src, t16, w, h, pw, ph, opaque);
    c3d_untile_rgba8(tiled, back, pw, ph);

    /* The inverse must be a bijection over the TILED domain: a permutation that is not one drops
     * or repeats texels, which reads on device as "the art is wrong" days later. The tiled word is
     * ABGR, so the expectation is the source through the same channel shuffle — comparing against a
     * raw RGBA word would fail on a CORRECT tiler, which is the mistake this driver's first cut made
     * (and the reason the check is spelled out rather than assumed). */
    for (uint32_t i = 0; i < pw * ph; i++) {
        uint32_t x = i % pw, y = i / pw;
        uint32_t sx = x < w ? x : w - 1, sy = y < h ? y : h - 1;
        if (back[i] != c3d_rgba_to_abgr(src[sy * w + sx])) {
            fprintf(stderr, "%s: untile is not the inverse at (%u,%u)\n", tag, x, y);
            return 1;
        }
    }

    char path[512];
    FILE *f;
    snprintf(path, sizeof path, "%s/c_%s_rgba8.bin", getenv("BAKE_TILE_OUT") ? getenv("BAKE_TILE_OUT") : ".", tag);
    if (!(f = fopen(path, "wb"))) { fprintf(stderr, "cannot write %s\n", path); return 1; }
    fwrite(tiled, 4, (size_t) pw * ph, f);   /* host is x86/ARM little-endian in both builds */
    fclose(f);
    snprintf(path, sizeof path, "%s/c_%s_16.bin", getenv("BAKE_TILE_OUT") ? getenv("BAKE_TILE_OUT") : ".", tag);
    if (!(f = fopen(path, "wb"))) { fprintf(stderr, "cannot write %s\n", path); return 1; }
    fwrite(t16, 2, (size_t) pw * ph, f);
    fclose(f);

    printf("[bake_tile] c        %-8s %ux%u -> %ux%u  bw=%d  %s\n", tag, w, h, pw, ph,
           (int) (pw >= w), opaque ? "RGB565" : "RGBA4");
    free(src); free(tiled); free(back); free(t16);
    return 0;
}

int main(void)
{
    if (one("pot", 16, 16, 1)) return 1;     /* no padding, opaque -> RGB565 */
    if (one("np", 24, 40, 0)) return 1;      /* non-POT (pad + clamp), alpha -> RGBA4 */
    return 0;
}
CEOF

# ── the Python side: the tool's OWN tiler, imported rather than reimplemented ────────────────────
cat > "$WORK/py_side.py" <<'PEOF'
import sys
sys.path.insert(0, sys.argv[1])
import bake_3ds as B


def synth(w, h, opaque):
    out = bytearray(w * h * 4)
    for y in range(h):
        for x in range(w):
            r = (x * 37 + y * 91 + 13) & 0xFF
            g = (x * 211 + y * 17 + 71) & 0xFF
            b = (x * 5 + y * 29 + 199) & 0xFF
            a = 0xFF if opaque else ((x * 13 + y * 53 + 7) & 0xFF)
            o = (y * w + x) * 4
            out[o:o + 4] = bytes((r, g, b, a))
    return bytes(out)


def one(tag, w, h, opaque):
    pw, ph = B.c3d_next_pot(w), B.c3d_next_pot(h)
    rgba = synth(w, h, opaque)
    open("%s/py_%s_rgba8.bin" % (OUT, tag), "wb").write(B.tile_rgba8(rgba, w, h, pw, ph))
    t16, fmt = B.tile_tex16(rgba, w, h, pw, ph, opaque)
    open("%s/py_%s_16.bin" % (OUT, tag), "wb").write(t16)
    print("[bake_tile] tool     %-8s %ux%u -> %ux%u  %s" % (tag, w, h, pw, ph, fmt))


OUT = sys.argv[2]
one("pot", 16, 16, True)
one("np", 24, 40, False)
PEOF

echo "[bake_tile] compile   $WORK/c_side"
$CC -O2 -Wall -Wextra -I"$ROOT/port/include" "$WORK/c_side.c" -o "$WORK/c_side" \
	|| fail "the header did not compile standalone (it must have no 3DS dependency)"
BAKE_TILE_OUT="$WORK" "$WORK/c_side" || fail "the C tiler failed its own inverse check"
python3 "$WORK/py_side.py" "$ROOT/tools" "$WORK" || fail "the bake tool's tiler failed to run"

for f in pot_rgba8 pot_16 np_rgba8 np_16; do
	if cmp -s "$WORK/c_$f.bin" "$WORK/py_$f.bin"; then
		echo "[bake_tile] match    $f  $(wc -c < "$WORK/c_$f.bin" | tr -d ' ') B"
	else
		fail "the tool's tile order/format disagrees with the shipped C on $f —" \
		     "a pre-swizzled bake would scramble every texture"
	fi
done

# The falsifier: a gate that cannot fail is not a gate. Flip one byte of the C payload and the
# comparison must notice. (The same defect class as the mesh bake's dead lookup: an equality check
# needs a deliberately broken input before it means anything.)
cp "$WORK/c_pot_rgba8.bin" "$WORK/c_pot_rgba8.bin.bak"
printf '\377' | dd of="$WORK/c_pot_rgba8.bin" bs=1 seek=17 conv=notrunc status=none
if cmp -s "$WORK/c_pot_rgba8.bin" "$WORK/py_pot_rgba8.bin"; then
	fail "a corrupted C payload still compared equal — the gate is not reading what it claims"
fi
mv "$WORK/c_pot_rgba8.bin.bak" "$WORK/c_pot_rgba8.bin"
echo "[bake_tile] falsified a corrupted C payload is detected"

echo "[bake_tile] PASS      the shipped C tiler and tools/bake_3ds.py's tiler agree byte for byte,"
echo "[bake_tile]           both tiers, POT and padded (non-POT) sizes, and the inverse is a"
echo "[bake_tile]           bijection"
echo "[bake_tile] NOTE      PICA silicon's agreement with this order is warranted by the Fast3D"
echo "[bake_tile]           route (hardware-verified), not measured here"
exit 0
