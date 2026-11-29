# `map` residual: the third paint writes the same depth with a *different texture bound*

- status: **superseded in part** (iter 68) — see
  [findings/p1-shadow-already-covers-the-third-paint.md](p1-shadow-already-covers-the-third-paint.md): the
  16×16/α-150 material is **not** missing from the native frame (16 draws carry it at frame 200) and the two
  arms land *different draws* on `(320,300)`, so the "different texture bound" reading below is a **coverage**
  disagreement, not a material one. §1's instrument (prim/env on both arms) and §5's two probes stand and were
  built in iter 68; the attribution does not. Original text follows.
- status_line_at_iter_67: **active** (iter 67) — the residual is now localised to ONE draw's material. Supersedes the
  "shade/texel sample differs" hand-wave of
  [findings/gbi-arm-pixel-watch-owner-colour-differs.md](gbi-arm-pixel-watch-owner-colour-differs.md) (iter 66)
  with a measured material row on **both** arms. Does not yet explain the frame; it locates the divergence
  one level deeper.
- date: 2026-11-29 (iter 67)
- seams: S1/S2 (the world mesh/material draws), `port/fast3d/gfx_pc.cpp` (publish), `port/fast3d/gfx_opengl.cpp`
  (reference probe), `port/src/tgfx_gl.c` (native probe)
- continues [findings/p1-aspect-x-parity.md](p1-aspect-x-parity.md) (iter 65) ← `p1-depth-parity-preprojection.md`
  (iter 64) ← `p1-map-residual-is-a-depth-tie-not-a-shade-defect.md` (iter 63)

**Scene.** `map` — `TUROK_WARP=0 TUROK_FAKEINPUT=10`, capture frame 200, 640×480
(`tools/golden_capture.sh:91`). Under `TUROK_NATIVE=all` this is the only scene failing the P1 gate
(`mae 0.92`, `bad_pct 0.9775%`, `max_delta 102`).

**Pixel:** `(320,300)` — the pixel the iter-66 reading named, where the reference paints
`(112,96,68)` and the native arm paints `(62,52,36)`.

---

## 1. What was missing, and the instrument added

The native probe (`pixwatch_draw`, [port/src/tgfx_gl.c:1594](../../../port/src/tgfx_gl.c)) reports
`kind id cc rm fl tex=(dims,hash)` per draw. The reference probe (`gfx_opengl_gbiwatch`,
[port/fast3d/gfx_opengl.cpp:933](../../../port/fast3d/gfx_opengl.cpp)) could name the covering
triangle and its interpolated z but **not what that triangle was drawn with** — so "the owner paints
a different colour" could only be read as a colour, never compared field-for-field.

This iteration publishes the flush's material identity from the interpreter at the one call site
every Fast3D arm goes through, `gfx_rapi->draw_triangles(...)` in
[port/fast3d/gfx_pc.cpp:517](../../../port/fast3d/gfx_pc.cpp) (publish block at
[port/fast3d/gfx_pc.cpp:489](../../../port/fast3d/gfx_pc.cpp), globals at
[port/fast3d/gfx_pc.cpp:330](../../../port/fast3d/gfx_pc.cpp)): `shader_id0` of the active combiner,
raw `rdp.combine_mode`, `rdp.other_mode_l`, `rsp.geometry_mode`, `rdp.prim_color`, `rdp.env_color`,
and the drawn tile's source bytes/dims/fmt. Cost is ten stores per flush on the normal path; the
FNV-1a content hash of the tile is computed only inside the armed probe.

★ **Vocabulary warning (do not repeat my first mistake).** The two arms do not share key spaces:
the native `cc=`/`rm=` are `MatKey` preset ids (`mat->key.combine` / `mat->key.render`,
[port/src/tgfx_gl.c:1644](../../../port/src/tgfx_gl.c)) while the reference prints the combiner's
`shader_id0` and the raw GBI `other_mode_l`; and the native `fl=` is `mat->key.flags`, **not** a
geometry mode (the reference's `geo=` is `rsp.geometry_mode`). Only **`prim`/`env` (RGBA8)** and the
**texture identity** are directly comparable across arms.

## 2. Measurement

Reference arm (`TUROK_NATIVE=0`), `TUROK_GBI_WATCH=320,300`:

```
[gbiwatch] #0 flush tris=2  cover=1 depth=1.000000000 -> (74,90,123,255)
[gbiwatch]   mat cc=0000000010001000 cm=001ff1fffef9e4f1 rm=c8112438 geo=00012205 prim=000000ff env=ffffff64 tex=8eac89f8 64x64 fmt=0200 bytes=2048
[gbiwatch] #1 flush tris=36 cover=1 depth=0.995725811 -> (39,41,39,255)
[gbiwatch]   mat cc=1000020d0000818a cm=009ffe4f020a2d12 rm=c8112438 geo=00012205 prim=000000ff env=ffffff64 tex=455bf35f 32x32 fmt=0002 bytes=2746
[gbiwatch] #2 flush tris=7  cover=1 depth=0.995424926 -> (112,96,68,255)
[gbiwatch]   mat cc=d000d00001088000 cm=001ff1fffef9ffff rm=c8104e50 geo=00010205 prim=ffffff96 env=ffffff64 tex=28d0168b 16x16 fmt=0401 bytes=256
```

Native arm (`TUROK_NATIVE=all`), `TUROK_NATIVE_WATCH=320,300`:

```
[watch] #0  M97  cc=13 rm=9 fl=00000005 tex=47 (64x16 hash=b0b9bdde112a44a7) z24=4294967295*z init -> (74,90,123,255)
[watch] #1  M152 cc=12 rm=9 fl=00000005 tex=65 (32x32 hash=3f93d100514a7772) z24=4276609790*z  was  -> (39,41,39,255)
[watch] #2  M101 cc=6  rm=8 fl=0000000f tex=51 (32x32 hash=f071b3a8f0682d74) z24=4275317502*z  was  -> (62,52,36,255)
```

Reproduce:

```bash
GFX=egl TUROK_OUT=/tmp/tb bash tools/build_port.sh release
E=$(env -u DISPLAY TUROK_CARTDATA=$PWD/src/PR/cartdata.dat TUROK_ROM=$PWD/baserom.us.v12.z64 \
    TUROK_WIN_W=640 TUROK_WIN_H=480 TUROK_FPS=0 TUROK_TICK_FPS=0 TUROK_WARP=0 TUROK_FAKEINPUT=10 \
    TUROK_MAX_FRAMES=240 TUROK_CAPTURE_FRAME=200 TUROK_CAPTURE_PATH=/tmp/x.png)
# reference
$E TUROK_NATIVE=0   TUROK_GBI_WATCH=320,300 TUROK_GBI_WATCH_FRAME=200 /tmp/tb/turok 2>&1 | grep gbiwatch
# native
$E TUROK_NATIVE=all TUROK_NATIVE_WATCH=320,300 TUROK_NATIVE_WATCH_FRAME=200 /tmp/tb/turok 2>&1 | grep '\[watch\]'
```

## 3. What the two rows establish

1. **The draw sequence aligns 1:1 for the first three paints**, and the first two agree **in colour**
   (`74,90,123` then `39,41,39`) in both arms. So the arms are not showing different scenes, a
   different camera, or a different draw order at this pixel.
2. **The third paint writes the same depth in both arms** — `z24 = 4275317502` (native row) equals
   the reference's `glReadPixels` depth `0.995424926 × (2^32−1)`. This is the *fourth* independent
   confirmation that the depth value agrees (after iter 63/64/65/66), and it is why the "depth tie"
   and "pre-projection z" hypotheses are dead rather than merely unsupported.
3. **The third paint's colour differs while its depth does not, and the comparable material fields
   differ too:** the reference issues it with `prim=ffffff96` (**prim alpha = 0x96 = 150**), `env=ffffff64`,
   `geo=00010205` (`G_ZBUFFER|G_SHADE|G_CULL_FRONT|G_FOG` — note: **no** `G_LIGHTING`) and binds a
   **16×16 `fmt=0401` = IA16 tile** (256 source bytes, content hash `28d0168b`). The native arm
   issues `M101` (`cc=6`, `rm=8`) with a **32×32 tile** (`hash=f071b3a8f0682d74`, `ts=3.05176e-05`,
   `q=0.03125` — i.e. internally consistent with 1/32, not 1/16).

   ⇒ The two arms are **not sampling the same texture** at this pixel. A texel-source difference
   explains the non-uniform channel ratio measured in iter 66 (`0.554 / 0.542 / 0.529` — a scalar
   multiply would be uniform, a *different texel* is exactly non-uniform).

## 4. What this does NOT yet say (open, do not over-read)

- **It does not prove the native `M101` texture is wrong.** The reference's `#2` flush holds 7
  triangles; the native `M101` draw is one staged mesh. If `M101` groups several sections with
  *different* materials and the native path pairs the whole mesh with one texture, the two arms would
  disagree exactly like this — but that is a hypothesis, not a measurement. The `MESHLOG`
  per-draw rows ([port/src/tgfx_gl.c:1417](../../../port/src/tgfx_gl.c)) are **not frame-gated**, so
  they cannot be aligned to frame 200 to test it (their `d=` ordinals are cumulative across the run —
  observed `d=1568…` with `TUROK_MAX_FRAMES=206`).
- `prim alpha = 0x96` on the reference's third paint is the one *state* field now visible that could
  also produce the difference on its own (an alpha-blended survivor would darken toward the
  background). It cannot be compared yet: the native probe prints neither `prim` nor `env`.

## 5. Next probe (named)

1. Print `prim`/`env` (RGBA8) in `pixwatch_draw` ([port/src/tgfx_gl.c:1642](../../../port/src/tgfx_gl.c))
   from the same values the native backend passes to its TEV/shader — that makes the two rows
   comparable in the *state* field as well as the texture field, and distinguishes "different texel"
   from "same texel, different blend/prim".
2. Frame-gate the `MESHLOG` rows (an `TUROK_NATIVE_MESHLOG_FRAME` alongside `_WATCH_FRAME`) so a
   watched mesh's `nv`/`ni`/material at frame 200 can be read; then check whether native mesh `101`
   spans more than one section/texture.

## Lessons (generalizable)

1. **When two arms disagree at one pixel, publish the *material* at the flush, not just the
   geometry.** Depth parity had been established four times; the missing half was "what was this
   triangle drawn with", and it took ten stores at one call site.
2. **Do not assume the two arms' field names mean the same thing.** `fl` was `mat->key.flags` on one
   side and a geometry mode on the other; publishing it unlabelled would have manufactured a fake
   difference. Label the provenance in the print and say in the finding which fields are comparable.
3. **A probe that is not frame-gated cannot be aligned with a frame-gated one.** `MESHLOG`'s cumulative
   draw ordinal made it useless for the one question it was reached for.
