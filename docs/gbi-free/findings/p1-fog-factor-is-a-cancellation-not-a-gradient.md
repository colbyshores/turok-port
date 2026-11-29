# `TUROK_TGFX_FOGSCALE` is not a ratio lever: Turok's fog factor is a cancellation of two ~1.6e4 terms

- status: **active** (iter 69) — an **instrument** finding + a **retraction**. It does not move the `map` gate
  (still `mae 0.92`, `bad_pct 0.9775%`); it retracts any fog-*ratio* reasoning built on `TUROK_TGFX_FOGSCALE`
  and it removes "the native fog factor is wrong" from the `map` residual's suspect list.
- date: 2026-11-30 (iter 69)
- seams: S2 (`turokMaterialFromSection` → `TGfxMaterial.flags`), S7 (the blob shadow, `geometry.c`
  `turokNativeStageShadow`), the two fog levers in `port/src/tgfx_gl.c` (`set_frame_uniforms`)
- continues (iter 68) ← `p1-shadow-already-covers-the-third-paint.md` ← `p1-third-paint-binds-a-different-texture.md` (67)

**Scene.** `map` — `TUROK_WARP=0 TUROK_FAKEINPUT=10`, frame 200, 640×480, `TUROK_NATIVE=all`
(`mae 0.9255`, `bad_pct 0.9775%`, `max_delta 102` vs the reference arm this turn).

---

## 1. What was tried, and the number that did not make sense

Iter 68 §5 named "print the fog term applied to the shadow draw" as the next probe, and the tree already
carries a fog-scale lever for exactly that purpose:

> `TUROK_TGFX_FOGSCALE=k` — "scale the native fog multiplier only, to measure the **RATIO** between the
> native and the GBI fog factor when the two paths disagree on a distance-gradient surface (a 2x error and a
> 1.05x error mean different bugs)" — [port/src/tgfx_gl.c:1270](../../../port/src/tgfx_gl.c)

Sweeping it on `map` (each arm a full capture, metric from `compare` normalised to 0-255):

| arm | mae vs reference | `bad_pct` (>10/255) |
|---|---|---|
| `TUROK_TGFX_FOGSCALE=1.0` | 0.9255 | 0.9775 % |
| `=0.99` … `=0.5` (and `TUROK_TGFX_NOFOG=1`) | **17.2093** | **42.5804 %** |

Every value below 1.0 — 0.98, 0.95, 0.9, 0.5 — produced a frame **pixel-identical to `TUROK_TGFX_NOFOG=1`**
(`compare -metric MAE` between them: `0 (0)`; the `0.99` arm differs from no-fog by only `0.235/255`), and
`=1.05` … `=2.0` produced 32.94. A lever whose response is a *step* at 1.0 is not a ratio lever, so the
lever was verified against the **fog factor image** instead of the shaded frame
(`TUROK_TGFX_FOGVIS=1`, which paints `v_fog` as greyscale — [port/src/tgfx_gl.c:287](../../../port/src/tgfx_gl.c)):

| `FOGSCALE` | 1.0 | 0.99999 | 0.999 | 0.99 | 0.9 | 0.5 |
|---|---|---|---|---|---|---|
| mean fog factor (`v_fog` image mean) | **0.319677** | 0.318965 | 0.248642 | 0.0307505 | 0.0307338 | 0.0307338 |
| fraction of pixels < 2 % fogged | 17.2 % | 18.6 % | 91.0 % | 91.1 % | 91.1 % | 91.1 % |

So the factor itself collapses — and the collapse is **linear with a slope of ≈ 71 per 1.0 of scale** down to
`0.999` (Δmean 0.071 for Δscale 1e-3), i.e. **1 % of the multiplier is ≈ 29 % of the entire 0-255 fog range**.

## 2. Root cause, measured (not inferred): the fog factor is a difference of two ~1.6e4 terms

`tgfx_set_fog` is handed the interpreter's own `rsp.fog_mul` / `rsp.fog_offset`
([port/fast3d/gfx_pc.cpp:3206](../../../port/fast3d/gfx_pc.cpp)), which are the two `int16` halves of the
`G_MW_FOG` word ([port/fast3d/gfx_pc.cpp:2469](../../../port/fast3d/gfx_pc.cpp)) that Turok emits with
`gSPFogPosition(dlp, (unsigned short) m_FogStart, 1000)`
([src/PR/tengine/tengine.c:1431](../../../src/PR/tengine/tengine.c)). A temporary print of the uploaded
uniforms (added, used, reverted) gave, for warp 0:

```
[fogdbg] fm=16000 fo=-15744 scale=1         uploadMul=16000    uploadOff=-15744
[fogdbg] fm=16000 fo=-15744 scale=0.99000001 uploadMul=15840.0002 uploadOff=-15744
```

The shader evaluates `fg = clamp(p.z / p.w * u_fogMul + u_fogOff, 0.0, 255.0)`
([port/src/tgfx_gl.c:254](../../../port/src/tgfx_gl.c)) — so at warp 0 the fog factor is

```
fg = clamp(z/w * 16000 − 15744, 0, 255)
```

i.e. **the whole 0-255 fog ramp lives inside `z/w ∈ [0.98400, 0.99994]`** — a 1.6 %-wide window of the depth
range. The factor is the difference of two numbers of magnitude 1.6e4, so multiplying *one* term by 0.99 moves
`fg` by `0.01 · 16000 = 160` of the 255 available units. `16000/255 ≈ 62.7` is therefore the amplification
factor from *relative* error in `mul` (or in `z/w`) to *fraction* of the fog range.

## 3. Two consequences

1. **RETRACTION — `FOGSCALE` sweeps in the record are a two-state switch, not a ratio measurement.** The
   numbers already banked in CLAUDE.md/`GBI_REMOVAL_PLAYBOOK.md` from iter 54 cluster by *side of 1.0*
   (`0.80/0.90/0.95 → 14.65` and `1.05/1.10/1.20 → 24.38`) — that is the same signature measured here, not
   five independent ratios. Any conclusion of the form "the native fog is ~1.05x the reference's" cannot have
   come from this lever. `FOGSCALE` is kept (it is harmless, and now understood) but it is **not** a ratio
   knob; a fog-parity question must be answered on the **factor image** (`FOGVIS`) or on the per-vertex byte.
2. **Fog is disfavoured as the cause of the residual's 15-20 LSB shading class.** The expression is
   *symmetric*: the reference evaluates the same `z/w·mul + off` in float on the same `int16` words
   ([port/fast3d/gfx_pc.cpp:1687](../../../port/fast3d/gfx_pc.cpp)), and truncates the result to a `uint8_t`.
   Because of the ≈63x amplification, fog parity is an extremely *sensitive* z/w test: a 0.1 % disagreement in
   `z/w` would move the fog by 16 of 255. But the one place both arms' `z/w` was measured it **agreed exactly**
   (the iter-63 depth tie, `z24 4275317502` identical in both arms, `findings/p1-depth-parity-preprojection.md`),
   so `z/w` agrees to ~1e-7 there and the fog to ~1e-5 of full scale. Iter 68 §3's arithmetic (native shadow
   source ≈ 26 grey vs the reference's ≈ 6, at the same depth, same `prim=ffffff96`) therefore cannot be
   "the fog term the S7 material applies" **and** a correct fog factor at the same time: it is a difference in
   what is being *mixed in* (fog colour / source colour / destination alpha), not in the factor.

## 4. Named next probe (falsifiable, and cheap)

Print the **reference's per-vertex fog byte** for the triangles covering the two S7 shadow pixels, next to the
formula above: Fast3D stores it in `loaded_vertices[i].fog` (`uint8_t`, written at
[port/fast3d/gfx_pc.cpp:1687](../../../port/fast3d/gfx_pc.cpp)) and `gfx_sp_tri1` already has the struct in
hand for the existing two-sided watch. If the reference bytes equal `clamp(z/w·16000 − 15744) / 1` at those
pixels, the residual's shading class is **not** fog and the next seam to instrument is the **source colour**
(the material's `prim`/`env` and the interpreter's `rdp.fog_color` → the shader's `u_fogColor`, i.e. is the
*fog colour* the arms mix toward the same value?). Printing `u_fogColor` on the native side and
`rdp.fog_color` on the reference side at the same draw is a two-line addition to the existing pixel watches.

## Lessons (generalizable)

1. **A diagnostic lever must be checked for monotonicity before it is used to estimate a ratio.** `FOGSCALE`
   looks like a proportional knob and is documented as one, but the quantity it scales is one term of a
   near-perfect cancellation, so it is a step function in practice — and a step function that is *identical to
   another lever* (`NOFOG`) will happily masquerade as a measurement. The tell was that three unrelated scales
   produced a byte-identical frame; that check (are two distinct settings the same image?) is one `compare`
   away and should run before the sweep is believed.
2. **Read the live uniform values before theorising about a shader's sensitivity.** `fm=16000, fo=−15744` is a
   one-line print and it turned a mystery ("a 1 % change wipes the fog") into arithmetic.
3. **An amplifier is also a detector.** The same 63x factor that makes `FOGSCALE` useless means fog is the most
   sensitive *cross-check* available that the two arms agree on `z/w`; using it as evidence *against* the fog
   hypothesis (rather than as a knob) is the reason this finding is worth writing down.
