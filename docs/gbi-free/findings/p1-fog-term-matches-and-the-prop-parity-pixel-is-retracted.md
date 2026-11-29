# `map`: the fog term is now measured on both arms and it MATCHES — which retracts the "prop parity pixel" and the fog explanation of the 15-LSB class

- status: **active** (iter 70) — one **measurement** (the fog term, both arms, same pixel, same draw class),
  one **refutation** (fog cannot explain the α-150 divergence), one **retraction** (iter 68's `(320,399)` is
  *not* a pixel both arms paint with the same draw). The `map` gate is unmoved (`mae 0.9255`, `bad_pct 0.9775%`).
- date: 2026-11-30 (iter 70)
- seams: S2 (`turokMaterialFromSection`), S7 (`turokNativeStageShadow`), the fog uniforms in
  `port/src/tgfx_gl.c` `set_frame_uniforms`, the two pixel probes
  (`port/src/tgfx_gl.c` `pixwatch_draw`, `port/fast3d/gfx_opengl.cpp` `gfx_opengl_gbiwatch`)
- continues (iter 69) ← `p1-fog-factor-is-a-cancellation-not-a-gradient.md` ← (68)
  `p1-shadow-already-covers-the-third-paint.md` ← (67) `p1-third-paint-binds-a-different-texture.md`

**Scene.** `map` — `TUROK_WARP=0 TUROK_FAKEINPUT=10`, frame 200, 640×480, `TUROK_NATIVE=all` vs `=0`.

---

## 1. The instrument (iter-69 §4's named probe, built)

Two additions, both probe-only:

1. **Reference side** — the flush publish (`port/fast3d/gfx_pc.cpp:503-521`) now also carries the **fog term**:
   `rdp.fog_color` RGB, `rsp.fog_mul`/`rsp.fog_offset`, the `G_FOG` geometry bit, and — accumulated in the
   vertex decode where `buf_vbo` receives `v_arr[i]->fog / 255.0f` (`port/fast3d/gfx_pc.cpp:2163`) — the
   **min..max of the interpreter's own per-vertex fog BYTE** for that batch. Printed by
   `[gbiwatch] mat … fogcol= fogMul= fogOff= geoFog= fogByte=a..b`
   (`port/fast3d/gfx_opengl.cpp`, the owner row the probe already printed).
2. **Native side** — `[watch] …` (`port/src/tgfx_gl.c` `pixwatch_draw`) now prints `fogCol=`/`fogMul=`/
   `fogOff=`/`fogOn=`, i.e. the exact uniforms `set_frame_uniforms` binds (`s_fog_rgba`, `s_fog_mul`,
   `s_fog_off`) plus whether the material's `TGFX_MF_FOG` survived the gate.

## 2. Measurement — the fog term agrees, on every field

At `(320,399)`, frame 200, the two arms' fog state is **identical**:

| field | reference (`[gbiwatch] mat`) | native (`[watch]`) |
|---|---|---|
| fog colour | `fogcol=485878` = (72,88,120) | `fogCol=72,88,120` |
| multiplier | `fogMul=25600` | `fogMul=25600` |
| offset | `fogOff=-25344` | `fogOff=-25344` |
| `G_FOG` / draw flag | `geoFog=1` | `fogOn=1` |
| factor at the pixel | `fogByte=11..22`, `13..20`, `15..18` (the three α-150 draws) | derived: window depth `z=0.995313` ⇒ NDC `0.990627` ⇒ `0.990627·25600 − 25344 = 16.0` ⇒ **16/255** |

`16` sits inside the reference's `11..22` band. **The fog factor and the fog colour match to the byte.**

So iter-68 §3's closing sentence — "the divergence **is** the fog term the S7 material applies" — **cannot
be right**: there is no divergence in the fog term to blame. (That inference was arithmetic over a source
colour difference, not a measurement of the fog inputs; §2 above is the measurement.)

★ **Side correction to iter 69**: iter 69 generalised "at warp 0 `fm=16000, fo=−15744`" from one print. The
words are **per region** (`gSPFogPosition(m_FogStart, 1000)`, `src/PR/tengine/tengine.c:1431`); at this draw
they are `25600 / −25344`. Same 256-wide numerator span, so the fog ramp lives in `z/w ∈ [0.99000, 0.99996]`
here (1.0 % wide) versus `[0.98400, 0.99994]` (1.6 %) at the iter-69 print. The 63× amplification finding
stands; the *constant* does not.

## 3. Retraction — `(320,399)` is not a pixel the two arms paint with the same draw

With the material rows now printed side by side on the α-150 stack itself:

| | reference | native |
|---|---|---|
| α-150 draw #1 | `cc=d000d00001080000 rm=c8112478 prim=e3f517ff` tile **32×32 `fmt=0200`** | `M36 cc=34 rm=24 prim=ffffff96 env=00000000` tile **16×16**, hash `736861646f773032` = ASCII `shadow02` |
| draws in the stack | 3 × 2-tri flushes | 3 × M36 |

`prim=e3f517ff` (α=255) with a 32×32 tile is **not** the S7 blob shadow, which is `prim=ffffff96` on the
16×16 `shadow_texture` ([src/PR/tengine/geometry.c:1567](../../../src/PR/tengine/geometry.c)). So the two arms
are once again painting **different draws** on that pixel — the native arm the staged S7 shadow, the reference
a different α-150 material — and iter 68's "coverage parity confirmed" reading of that pixel is **retracted**.
The "native shadow darkens ~15 LSB less" number therefore compared two non-identical stacks and says nothing
about S7's material.

What *is* a same-draw comparison on this pixel is the **first** paint: reference `#1 (55,65,53)` (16-tri world
flush) vs native `#1 M13 (56,66,54)` — Δ ≤ 1. That is the parity datapoint, and it is at parity.

## 4. Where this leaves the `map` residual (honest)

- Three iterations of pixel-level attribution on this scene have each ended in a **coverage** disagreement, not
  a material one (iter 67 texture, iter 68 material, iter 70 draw identity). The lesson is structural: on a
  frame where the native path **re-stages** draws (S7 shadow records, S10 2D, S11 lines), a pixel is not a
  stable identifier of a draw, and the reference's flush boundaries do not align with the native mesh
  boundaries — so a pixel is the wrong probe for a *material* question here.
- The residual is 0.98 % of the frame; three α-150 shadow quads cannot own it (iter 68 §4 said the same). The
  remaining candidate classes are **ordering/coverage** (which draw wins a partially covered pixel) and the
  interpolated-depth class already documented for `w0`'s well/wall.
- The probe to run next is therefore **not** another pixel: it is a whole-frame **draw-identity census diff** —
  bucket every draw in frame 200 on each arm by `(combiner class, render mode, prim, env, texture hash)` plus
  its projected AABB, and diff the two populations. `TUROK_NATIVE_MESHLOG=-1 TUROK_NATIVE_MESHLOG_FRAME=200`
  already produces the native side (404 rows); the reference side needs one frame-gated `[census]` line at the
  flush publish. That turns "some pixel was painted by a different draw" into "N draws exist in one arm and not
  the other", which is a *fixable* statement.

## Lessons (generalizable)

1. **Instrument the input, not the symptom.** Two iterations reasoned about the fog term from a *colour
   difference*; printing the six numbers the shader actually receives (`fogCol`, `fogMul`, `fogOff`, the
   per-vertex byte, the derived factor) settled it in one capture and refuted the hypothesis outright.
2. **A pixel is only a probe if both arms paint the *same draw* on it.** With staged records (S7/S10/S11) the
   native arm's draw boundaries differ from the interpreter's flushes, so "same depth, same material, same
   stack depth" can all hold while the two runs paint *different draws*. Print the *draw identity* on both arms
   before believing any per-pixel material comparison — the affordable way to keep that honest is a
   whole-frame census diff, not another pixel.
3. **A per-region constant is not a per-scene constant.** `G_MW_FOG` words come from
   `gSPFogPosition(m_FogStart, 1000)` per region, so a formula read off one warp-0 print does not transfer —
   print them at the draw under investigation.
