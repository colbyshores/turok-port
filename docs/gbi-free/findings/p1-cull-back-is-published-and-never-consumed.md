# P1 `map`: the residual is the native *world* path and nothing else — and `TGFX_MF_CULL_BACK` was published by the mesh builder and consumed by no one

**Iteration 90. Seam: S1/S2 (world mesh + section draw). Result: a real fidelity defect found and
fixed (measured on `w6000` + `fx6000`); `map` does not yet cross the coverage gate.**
One file changed, `port/src/tgfx_gl.c` (PC-GL backend only — the whole TU is inside
`#if defined(PLATFORM_PORT) && !defined(PLATFORM_3DS)`, so the 3DS build compiles an empty object).

## 1. First, the composition of the failing population (which nobody had measured)

`map` fails at `bad_pct 0.6784 %` against a `0.5 %` gate; iter 88 closed the texgen-uv class and
handed over one pixel. So the first question is not "what is wrong at that pixel" but "what is the
*population*" — 0.68 % of 307200 is ~2085 pixels, and iter 88 had explained one of them.

Classifying the 2085 by screen region (`docs/gbi-free/ab/png/map-{ref,native}.png`, threshold
`>25/255`, 40x40 grid) gives one dominant cluster and three minor ones:

| cluster | px | what it is |
|---|---|---|
| y 0..120, x 150..400 | **1035** | the sky band |
| y 320..400, x 440..640 | 326 | jungle terrain on the right |
| x 315..340, all rows | 260 | a thin vertical structure |
| left edge x 40..120 | ~250 | terrain |

So half the residual lives in the sky band — which looks exactly like the S6 story `sun` turned out
*not* to be (iter 89).

**Instrument defect worth recording while I was here:** `AB-REPORT.md` prints
"`bad_pct (>10/255)`", but `tools/golden_ab.sh:64` sets `FUZZ=10` and passes it as
`compare -metric AE -fuzz 10%` — and ImageMagick's `-fuzz` is a percentage of the **quantum range**,
i.e. `25.5/255` in an 8-bit image, not `10/255`. Measured on the same pair: `>10/255` = 1.79 %,
`>25/255` = 0.679 % (the number the tool reports). The gate is being applied at >25, so the *verdict*
is consistent with itself and nothing needs re-litigating — but the printed threshold is not the
applied threshold, which is the same defect class the tool's own header warns about ("a report whose
printed threshold is not the one being checked"). Two-line fix, next time that file is open.

## 2. Attribution: only S1 and S2 move this frame

Ablation on the live mask, one capture each (4 s/run, same binary, `--mask` minus one seam), metric
computed against the reference PNG:

| mask | mae | bad_pct | sky band px |
|---|---|---|---|
| `all` | 0.768 | 0.6787 | 1035 |
| all **− s6** | 0.768 | 0.6787 | 1035 | ← **pixel-identical to `all`** |
| all − s3 | 0.768 | 0.6787 | 1035 |
| all − s5 | 0.768 | 0.6787 | 1035 |
| all − s7/s8/s9/s10/s11/s12/s13 | 0.768 | 0.6787 | 1035 |
| all **− s1** | 0.006 | 0.0000 | 0 |
| all **− s2** | 0.006 | 0.0000 | 0 |
| `0` (reference) | 0.000 | 0.0000 | 0 |

Two facts, both stronger than a bisect usually gives:

* **S6 is provably not involved.** Removing it changes nothing at all — not "a little", *identical
  pixels* (verified by array equality, not by the rounded metrics). The sky band's differences are
  therefore world geometry (foliage/silhouettes against the sky), and filing them under "the sky" is
  the same mistake iter 89 caught for `sun`.
* **Removing S1 *or* S2 makes the frame bit-identical to the reference** (mae 0.006 = PNG-independent
  capture noise). So the entire residual of the hardest scene in the suite is the native *world* path,
  and there is no third contributor to hunt.

## 3. The worst sky-band pixel is a which-surface-wins disagreement, not a texel

`TUROK_GBI_WATCH=183,18` / `TUROK_NATIVE_WATCH=183,18`, frame 200, 640x480:

```
reference #0 sky      z=-1.0                     -> (74,90,123)
reference #1 cover t8 z=1214.781598 z24=3200782870 geo=00012205 (TEXGEN) -> (106,113,123)   ← winner
reference #2    (cover=0)
native    #0 M97      z24=4294967295             -> (74,90,123)
native    #1 M159 t3  z=864.522503  z24=1619378018 fl=00000431 (fog|clampS|clampT|alpha-mask)
                                                 -> (56,75,58)                              ← winner
```

Both arms agree on the under-draw (the sky, `(74,90,123)`); they disagree on what covers it. The
reference resolves a **texture-gen** surface at depth `0.9980`; the native arm has **no covering
texture-gen triangle at that pixel at all** and instead wins with a foliage cutout at depth `0.9967`
whose NDC corners differ from the reference's. A global image shift does not help either (dx,dy over
±2: every shift is worse, unshifted is optimal), so this is not a half-texel/sampling offset.

Conclusion: iter 88's uv class is **closed** — the disagreement is that the native arm draws a
nearer surface the reference does not draw there.

## 4. The defect: `TGFX_MF_CULL_BACK` has no consumer on either backend

Hunting that, the mechanical check `grep -rn TGFX_MF_CULL_BACK` over the whole tree returns exactly
**two** hits: the enum (`port/include/turok_gfx.h:199`) and the writer
(`src/PR/tengine/geometry.c:850-852`, `if (!(matFlags & MATERIAL_TWO_SIDED)) flags |= TGFX_MF_CULL_BACK;`).
Nothing reads it. The reference culls per triangle in the interpreter
(`port/fast3d/gfx_pc.cpp:1911-1945`: NDC-space `cross = (v1-v2)x(v3-v2)`, `G_CULL_BACK` drops
`cross >= 0`, with a `w<0` sign flip), and the native paths — GL *and* Citro3D
(`grep -n "cull" port/src/tgfx_c3d.c` → a comment only) — simply never cull. So every single-sided
surface in the world was being drawn double-sided in the native arm: extra back faces, dark and unlit,
sitting **in front of** whatever the GBI shows through. That is precisely the shape of the disagreement
in §3.

**The fix** (`port/src/tgfx_gl.c:2388-2410`, inside the existing save/restore block that already
protects the VAO/scissor state from the interpreter): enable `GL_CULL_FACE` + `GL_BACK` + `GL_CCW` for
draws whose material carries the flag, disable it otherwise, and restore the previous cull enable on
hand-back — because Fast3D culls by *not submitting* and never enables `GL_CULL_FACE`, so leaving ours
on would silently drop **its** back faces.

**The winding was measured, not assumed.** The reference's test is NDC-space; the clip→window
transform flips y, which negates the cross, so the GBI's surviving faces should be CCW-positive in
window space = GL's default front face. Built and A/B'd on the same scene: `GL_CCW` gives `map`
mae 0.768 / 0.678 %, `GL_CW` gives **mae 28.268 / 67.85 %** — the hypothesis is falsified in the other
direction, hard. (Saved an hour of "why did half the level vanish".)

## 5. Measured effect (`tools/golden_ab.sh --mask all`, same binary)

| scene | before (mae / bad_pct) | after | gate |
|---|---|---|---|
| `w6000` | 0.62 / 0.4043 % | **0.54 / 0.2887 %** (0.2904 on the final-tree re-run) | PASS (improved) |
| `fx6000` | 0.45 / 0.2845 % | **0.40 / 0.1891 %** (0.1888 on the final-tree re-run) | PASS (improved) |
| `map` | 0.77 / 0.6784 % | 0.77 / 0.6784 % | FAIL (unchanged; run-to-run spread ±0.002 %) |
| the other eight | unchanged | unchanged | PASS |

**Instrument caveat measured while verifying the above:** the metric is reproducible frame-to-frame
(the same binary gives identical numbers on repeated runs — `pause` 0.0124 %, `tint` 0.0202 %, three
times), but it is *not* stable build-to-build at the ~0.02 % level: the pre-change build and the
cull-patched build that was measured immediately report `tint` 0.0033 % / `pause` 0.0075 %, while a
rebuild of the *same* cull-patched source reports `tint` 0.0202 % / `pause` 0.0124 %. So a claimed
improvement must either be same-binary (`--bin`, as §5's `w6000`/`fx6000` rows are) or much larger than
~0.02 % — and a claimed 0.02 % regression between two builds is not evidence of anything.

So closing the cull gap is worth ~0.12 % of coverage on `w6000` and ~0.10 % on `fx6000` — it is a
genuine parity improvement, and it does **not** close `map`, which means the `map` survivor is a
*double-sided* surface (or a geometry/cull-independent difference), not a culled back face.

## 6. Next named probe (do not re-derive this)

`map` is now a single question: **at (183,18) the native arm wins with a foliage cutout
(`fl=…431` = fog + clamp + alpha-mask, i.e. `MATERIAL_MASK`, no cull bit) at z24=1619378018 that the
reference simply does not have covering the pixel.** Two candidates, distinguishable in one run:

1. The reference *has* the triangle but its `MATERIAL_MASK` alpha test discards the fragments
   (`opt_texture_edge` → `texel.a > 0.19 else discard`, `gfx_opengl.cpp:538-540`), and the watch probe's
   coverage list is per-*draw* rather than per-*fragment*, so it never shows a fully-discarded draw as
   "covering". Then the native arm is missing the 0.19 edge discard for `rm=6` — i.e. that render-mode
   id does not map to a `TGFX_RM_*_TEX_EDGE` variant while the GBI's `other_mode_l` does carry
   `CVG_X_ALPHA`.
2. The reference genuinely has different geometry there (S1 mesh-build/fan difference for that mesh).

Discriminator: log, per draw on the reference arm, `other_mode_l & CVG_X_ALPHA` **and** whether the
fragments were discarded — or, cheaper, capture `map` with `--mask all` after forcing `s_tex_edge = 1`
for every `TGFX_MF_ALPHA_MASK` draw and see whether `bad_pct` *rises* (⇒ the native arm was over-drawing
there, i.e. candidate 1) or stays (⇒ candidate 2).

## 7. Rules

* **A flag the mesh builder publishes and nobody reads is invisible until it is measured.** The
  `TGFX_MF_*` set is the native path's whole contract with the game; a `grep` for each member's
  *consumers* (not its writer) is a five-minute audit that finds this class. `TGFX_MF_CULL_BACK` had
  been published since S2 landed and had never once affected a pixel.
* **Restore interpreter state you borrow.** The cull enable is saved/restored for the same reason the
  VAO and scissor are: Fast3D's draws assume their own GL state and it culls by not submitting. Any new
  per-draw GL state belongs inside that same block.
* **A visible-coverage gate needs a population census before a pixel hunt.** One iteration was spent on
  iter 88's worst pixel, which was 1/2085 of the failure. Grid the diff first (four regions here), then
  attribute by seam ablation (S1/S2, one capture each), then look at a pixel.
* **"The scene is named after a seam" is not attribution.** `sun` was not S6/S12 (iter 89); `map` is not
  S11, and it is not S6 either even though half its residual is in the sky band.
