---
title: 3DS-1 — the native PICA vertex shader, and the two operand rules that shape every line of it
type: finding
status: verified
created: 2026-11-29
updated: 2026-11-29
source: port/fast3d/shaders/tgfx_native.v.pica, port/src/tgfx_c3d.c, port/src/turok_gfx.c, Makefile.3ds
confidence: high
project: turok
tags: [gbi-free, native-renderer, 3ds, pica200, vertex-shader, ifu, operand-order, out-read-alias, uniform-register-allocation]
---

# 3DS-1 — the native PICA vertex shader

## What landed

`port/fast3d/shaders/tgfx_native.v.pica` (848-byte `.shbin`), wired through the existing
picasso+bin2s rule pattern in `Makefile.3ds` (`NATIVE_SHADER_O`), parsed and initialised in
`tgfx_init()` (`port/src/tgfx_c3d.c`, `c3d_native_shader_init`). It computes, on the GPU, the
whole set of terms the PC leg's GL vertex stage computes (`port/src/tgfx_gl.c`, the `VS` string):

| term | PC GL source of truth | PICA uniform |
|---|---|---|
| object → clip | `u_mvp * a_pos` | `mvp[4]` |
| texcoord scale / bias | `a_uv * u_texScale + u_uvBias` | `uvx[0]` |
| integer-texel UV quantize | `floor(a_uv*u_texQ)*u_uvStep + u_uvBias` | `uvx[1]` + `uv_quant` |
| `G_TEXTURE_GEN` reflect map | `dot(nrm,lookat)/(±)…*texScale*65536` | `tgv[2]`, `uvx[2]`, `texgen_en` |
| per-vertex lighting | ambient + Σ max(0,n·l)/127·col, clamp | `lights[9]` + `light_en` |
| fog factor | `clamp(z/w*fogMul+fogOff,0,255)/255` | `fogv[0]` + `fog_en` |
| u8 colour normalisation | `GL_TRUE` on the attribute | `mul outclr, inv255, incn` |

## Deviation from the box, and why: ONE program, not one per material

The 3DS-1 box says *"PICA vertex shader programs, **one per material**"*. That is a GL-ism. Two measurements
say so:

1. **`ifu` is a uniform-conditional branch.** It is resolved once per draw call by the shader unit, not per
   vertex. So a variant costs the draws that don't use it a single bool test — nothing like the per-draw
   cost a GL program switch implies.
2. **The PICA200 vertex shader has ~96 instruction slots total** and a small shader cache. N programs each
   occupy a slot and each force a `shaderProgramUse` switch whenever the material changes; Turok changes
   material per geometry section, i.e. hundreds of times a frame.

Both references do it the same way: `../perfect_dark/port/fast3d/shaders/pdgfx.v.pica` carries
`texgen_en` / `light_en` / `tc1_fix` / `lodf_prim` as `ifu` bools on one program, and the PC leg is a single
GL program driven entirely by uniforms (`tgfx_gl.c` has one `s_prog`; its combiner is fragment-side and
becomes TEV stages in 3DS-2). Keeping one program also keeps the two arms structurally comparable, which is
what makes a PC A/B *and* a device A/B meaningful.

`MAX_LIGHTS` is 4 in the interpreter (`port/fast3d/gfx_pc.cpp:60`), so the lighting block is unrolled to
ambient + 4 lights = 16 instructions rather than a dynamic loop the f24 unit cannot express.

## ★ The rule that shapes every line: uniforms/constants are **source1-only**

The first draft failed to assemble with `error: invalid source2 register: tgv` — on the *first* line that
put a `.fvec` in the second operand slot. That is the whole story:

> **On the PICA200 vertex shader, a `.fvec` (uniform) or `.constf` (constant) register is only encodable in
> the source1 slot. Source2 must be a temp register or an attribute.**

Consequences, all visible in the shader and all invisible in a GL-flavoured mental model:

- `dp3 r5.x, r3, lights[1]` is **illegal**; the legal form is `dp3 r5.x, lights[1], r3` (dp3 is symmetric, so
  this costs nothing).
- `add r9.x, r9.x, uvx[0].z` is illegal; `add r9.x, uvx[0].z, r9.x` is the fix.
- `max r5.x, r5.x, zerovec.x` is illegal — which is *why* every `max`/`min` in `pdgfx.v.pica` already carries
  the constant first (`max r3, tgneg, r3`, `min r8, c255, r8`). That convention is not style; it is forced.
- `mad` is avoided entirely (its src3 has its own encoding limits), so the two-step `mul` + `add` form from
  PD is kept even where `mad` would be shorter.
- Attributes **are** legal in source2 (`dp4 r0.x, mvp[0], inpos`), which is what makes the natural writing
  of the transform work.

A first-draft shader written by analogy with GLSL will therefore fail on roughly every line and the error
messages name the *uniform*, not the slot — so the failure reads as "this uniform doesn't exist" when in fact
it exists and is `mvp[0]`. The mental fix: **read every 3-operand PICA instruction as
`op dst, uniform_or_const_or_temp, temp_or_attr`.**

## ★ Second rule: never read an output register as a source

picasso encodes an out-register read at source1 ids `0x00..0x0F` — the same id space the vertex
**attributes** are read at. So `mov r, outpos` silently fetches attribute v0, not what was just written
(Perfect Dark measured this: a `mov outtc1, outtc0` sampled the stored normal and measured black — PD
§44.801d7aq). The clip position here is therefore accumulated in **temp `r0`** and copied to `outpos` once,
which is also what makes the fog block's legit `r0.z` / `r0.w` read possible at all.

## ★ Third rule: the u8 colour attribute is not normalised

`TGfxVtxN64.cn` is `uint8_t[4]`. The GL arm binds it `GL_UNSIGNED_BYTE, GL_TRUE` (`tgfx_gl.c`
`attribs_static`) so the shader sees 0..1; the PICA delivers **0..255** and has no normalised-integer format.
`mul outclr, inv255, incn` is the one instruction that makes the two arms agree. Without it every component
≥ 1 clamps to 1.0, `GPU_PRIMARY_COLOR` is white for every vertex, and a `MODULATE(PREVIOUS, PRIMARY)` TEV
stage becomes a no-op — the surface renders too bright / wrong hue while every data-side probe still matches.
Vault: `30-architecture/patterns/pica200-integer-vertex-attributes-are-not-normalised.md`. The trap is that
force-black and force-red both "pass"; only a mid-grey (0x808080) proves the scale.

Note the same slot is the **normal** for `light_en`/`texgen_en` materials, and an int8 normal arrives as
0..255 too, so it is reinterpreted as `cn - 256*(cn >= 128)` (`slt` → `mul` by -256 → `add`). A naive
`cn*255-128` maps byte `0x7F` (+127) to -1 and rotates every normal 180°.

## ★ Fourth: the fog factor rides the shade alpha

The PICA gives the TEV exactly **one** interpolated per-vertex value (`GPU_PRIMARY_COLOR`), and all three
texture units are spoken for on this game (unit 2 is the load-bearing constant-1.0 source for the combiner's
`0`/`1` literals). So the fog factor is written to `outclr.a` when `fog_en`, exactly as the Fast3D backends
here do. This is only valid for a draw whose output alpha does not depend on the shade — 3DS-2 must route
shade-alpha materials to the per-DRAW factor in a TEV stage constant (the documented perVertexFog/perDrawFog
split). The shader states the constraint rather than silently assuming it.

## The verification, and what it does and does not prove

`tgfx_init` is now called **eagerly** from `turokGfxInit` (right after `gfx_init`, so the backend context
exists) instead of lazily on the first mesh create. Reason: with `native 0` — the 3DS default — nothing
touches the HAL at all, so a program that failed to assemble, or a uniform that resolved to `-1`, stayed
invisible until someone armed the seam *and* loaded a level. Eager init makes it a boot-time fact.

Measured, boot.log on Mandarine (warp 2000):

```
[tgfx3ds] native vshader: shbin=848B loc mvp=0 uvx=4 tgv=8 lights=10 fogv=19 \
          bools uv_quant=0x68 texgen=0x69 light=0x6a fog=0x6b
[tgfx3ds] native vshader ready (3DS-1)
```

Three things are being *observed* rather than assumed:

- **the float register bases are exactly the declaration order** — `mvp[4]` at 0..3, `uvx[4]` at 4..7,
  `tgv[2]` at 8..9, `lights[9]` at 10..18, `fogv[1]` at 19. That is the allocator confirming the layout the
  C side will write to, so 3DS-2/3-3 can use these bases directly instead of re-deriving them.
- **the bools resolve to `0x68..0x6b`**, not `0..3`. `C3D_BoolUnifSet` subtracts `0x68` itself and wants the
  RAW id; a `< 16` range check — the obvious guard — rejects every valid value and turns every bool write into
  a silent no-op (PD measured `texgen_en = 104 = 0x68`). The guard here is `0x68..0x77` and the log prints hex.
- **the world still renders through Fast3D** (7973 colours in the captured frame), i.e. the fail-safe is
  intact: `tgfx_native_draw_supported()` is still 0, so opening the shader changed nothing on screen.

What this does **not** prove: that the shader draws a correct pixel. Nothing consumes its uniforms yet —
that is 3DS-2 (TEXENV/blend/depth from the material key) and 3DS-3 (`C3D_BufInfo` + the draw). Until a frame
comes out of it, every claim about its arithmetic is "transliterated from a measured PC leg", not "verified".

PC arm re-checked at the same time, because the eager init touched shared code: `w0` re-captured with the
shipped binary vs the stored golden is **MAE 0.035/255** (1809 of 307200 pixels differing at all, Q16 raw
9.007) — inside the recorded build-to-build drift and far inside the `mae ≤ 2` "imperceptible" gate. So
moving init earlier is render-neutral, measured rather than argued. The EGL arm also logs
`[tgfx] OpenGL backend ready (prog=3)` at boot now.

## Next

- **Measure the S1 retained-table linear cost at warp 2000 with `native s1` armed** — live and peak, not the
  cumulative `total` the existing instrument prints. That budget is what 3DS-3's retained VBOs and 3DS-5's
  linear-memory rule are judged against, and it must be known *before* the draw exists, because the linear
  heap is the tightest FCRAM slice on an Old 3DS.
- 3DS-2: material key → `C3D_TexEnv` (6 stages) + `C3D_AlphaBlend`/`C3D_DepthTest`. This is where the PC
  leg's combiner work has to be *re-expressed*, not translated: 16 selectors → stage graph.
- 3DS-3: `C3D_BufInfo` with the attribute layout above (`v0 GPU_SHORT×3`, `v1 GPU_SHORT×2`,
  `v2 GPU_UNSIGNED_BYTE×4`, stride 16) + `C3D_DrawArrays`, gated on `tgfx_c3d_native_shader_ready()`.
