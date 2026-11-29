---
title: "Per-vertex quantity parity (int shade, uint8 fog, 1/32-texel UV) is NOT the native/GBI residual — and Fast3D's negative-w fog guard must not be copied into a vertex shader"
type: finding
status: active
created: 2026-11-29
updated: 2026-11-29
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free]
---
# Per-vertex quantity parity is not the residual; the negative-w fog guard does not transfer

## Finding

`texture-set-parity-and-residual-quantization.md` (iter 32) left one falsifiable hypothesis open:
that warp 0's zero-mean, content-correlated speckle is the **number format** of the interpreter's
per-vertex quantities (integer shade accumulation, `uint8_t` fog factor, 1/32-texel UV
truncation) versus the native path's floats. It is **not**. All three were implemented behind one
A/B lever and measured: the faithful quantized variant is **0.05–0.07 `mae` WORSE** on the three
scenes that carry the residual, so the residual is the AA/RA coverage floor this port cannot
reproduce bit-exactly, not a precision gap.

Two by-products, both kept:

1. **A real latent bug in the native draw was found and fixed**: the CPU near-clip path sets
   `u_texScale = (1,1)` (its uv are pre-normalised) and nothing restored it for the *next* draw
   when `tgfx_bind_material` de-duped (a de-dup skips `set_frame_uniforms`). Re-asserting the
   texture-scale/UV-quantizer uniforms **per DRAW** is worth `mae 4.01 → 3.65` at warp 6000.
2. **Fast3D's negative-w fog guard does NOT transfer to a vertex shader.** Copying
   `winv = 1/w; if (winv < 0) winv = INT16_MAX;` (`port/fast3d/gfx_pc.cpp:1636-1641`) verbatim
   made warp 2000 **much worse** (`mae 3.63 → 8.61`); reverting to the plain `p.z / p.w` restored
   3.63 exactly. The interpreter computes fog on the **CPU for every vertex it is handed**, while
   the GPU only shades fragments that survive its own clipping, so the two disagree about
   which vertices the guard should ever apply to.

## Evidence

The interpreter's three quantizations, read from the source actually executed:

* **UV** — `port/fast3d/gfx_pc.cpp:1524-1525`: `short U = v->tc[0] * rsp.texture_scaling_factor.s >> 16;`
  (integer multiply, `>>16`, then `/32` and `/width` at `:2043-2063`). Our raw polystream `s,t`
  *are* that `tc`, so the exact reference sample is `floor(s * q) / (32*width)` with
  `q = factor/65536`; the float path `s * tex_scale` differs by up to 1/32 texel.
* **Shade** — `port/fast3d/gfx_pc.cpp:1541-1554`: `int r = ambient_col; … r += intensity*col;`
  i.e. a truncation to whole 1/255 steps **after every light**, then `d->color.r = r > 255 ? 255 : r`.
* **Fog** — `port/fast3d/gfx_pc.cpp:1645-1653`: `d->fog = clampf(z*winv*mul + off, 0, 255)` into a
  `uint8_t d->fog` (`:87`), re-expanded at `:2097`, so the reference truncates the factor to
  1/255 **before** interpolating it.

Implemented in `port/src/tgfx_gl.c` (`u_qlit`/`u_qfog` uniforms, `upload_uv_uniforms()`,
`quant_mask()`), the quantizer riding `TGfxMaterial.tex_q_s/tex_q_t`
(`port/include/turok_gfx.h`) filled from `multU/multV` in
`src/PR/tengine/geometry.c:653-666`.

A/B, `tools/golden_ab.sh --no-build --mask s1,s2`, EGL 640x480, frame 120,
`TUROK_NATIVE_QUANT` selects the variant:

| scene | QUANT=0 (float, pre-change) | QUANT=7 (faithful quantization) |
|---|---|---|
| w0 | `mae 4.46` / max_delta 87 / diff_pct 84.59 | `mae 4.53` / 87 / 83.89 |
| w2000 | `mae 3.63` / 55 / 94.30 | `mae 3.69` / 55 / 94.32 |
| w6000 | `mae 3.65` / 143 / 67.07 | `mae 3.70` / 143 / 66.78 |

Per-bit isolation at w2000 (one build, four runs) shows the three bits are individually and
jointly within ±0.07 `mae` of the float path (`QUANT=0` 8.61, `1` 8.63, `2` 8.61, `4` 8.66
before the two by-products below were fixed; same ordering after).

The **negative-w fog guard** experiment: with `winv = 1/p.w; if (winv < 0) winv = 32767;` in the
vertex stage, w2000 read `mae 8.61` / `diff_pct 94.77`; reverting to `p.z / p.w` in the same tree
read `mae 3.63` / `94.30` — bit-for-bit the pre-change baseline. w0 and w6000 were unaffected by
that form, so the effect is scene-specific (w2000 is the fog-dominant scene).

The **per-draw uniform leak** fix: the clipped branch (`port/src/tgfx_gl.c`,
`tgfx_draw_mesh_mvp`) leaves `u_texScale = (1,1)` and a zero UV quantizer; a following draw whose
`TGfxMaterialKey` matches the previous one de-dups inside `tgfx_bind_material` and therefore never
re-runs `set_frame_uniforms`, inheriting those values. Re-asserting `u_texScale` +
`upload_uv_uniforms()` for **every** draw (both branches) moved w6000 `mae 4.01 → 3.65` with no
change to w0/w2000.

## Applies to

* **S2 / combiner fidelity (Phase 1)** — closes the "number format" line of enquiry; the next
  honest step on warp 0/w2000 is not more per-vertex precision.
* **Any Fast3D→native port that mirrors per-vertex fog in a shader** (Turok 2, the other
  Iguana-lineage engines, and PD/gdx-3ds if they ever add a shader fog path): copy the *formula*
  from `gfx_pc.cpp`, not the interpreter's host-side guards — a CPU pass sees vertices the GPU
  clipper removes, so `winv < 0` (and any equivalent "unreachable vertex" special case) changes
  pixels the reference never shaded.
* **Any port with a per-draw state de-dup on a material bind**: uniforms that the bind normally
  sets must also be re-asserted per draw when a *different code path* (here the CPU near-clip) can
  override them, or the de-dup silently propagates the override to the next draw.

## Implications

* Keep the quantizer **default OFF** (`quant_mask()` defaults to 0) with
  `TUROK_NATIVE_QUANT=7` as the lever to render the faithful variant; the code stays because it
  documents the reference behaviour and is now measured rather than assumed.
* The per-draw UV/texture-scale re-assert is a **keeper** (a real bug: `w6000 mae 4.01 → 3.65`) and
  is unconditional — it neither depends on nor enables the quantization.
* Do not chase `diff_pct`: at these three scenes it stays 66–94 % for AA/RA coverage reasons. `mae`
  and `max_delta` remain the gate (iter 17/32).
* Next candidates for the remaining `mae` on w0/w2000 are unchanged by this turn: the sky (S6), the
  single staged near-straddling ground record, and morph-section staleness — not precision.
