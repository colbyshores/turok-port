# Depth parity: the native path now submits the interpreter's own clip floats (and the tie it was meant to remove is still there)

- status: landed, measured — **improves `map` (mae 1.74 → 0.92, bad_pct 2.404% → 0.978%), still FAIL**;
  the iter-63 "ULP depth tie" *hypothesis for the watched pixel is now refuted by measurement*
- date: 2026-11-29 (iter 64)
- seams: S2 (mesh/mat draw) + S6/S8 (dynamic draws), `port/src/tgfx_gl.c`
- continues [p1-map-residual-is-a-depth-tie-not-a-shade-defect.md](p1-map-residual-is-a-depth-tie-not-a-shade-defect.md)

## What landed (default ON, `TUROK_NATIVE_PREPROJ=0` is the A/B lever)

The native GL path used to hand GL an object-space vertex and the live MVP, letting the GPU evaluate
`MP · v` with its own rounding; the interpreter projects on the CPU
(`port/fast3d/gfx_pc.cpp:1494-1497`). It now does the same CPU projection, in C, with that expression
verbatim, and submits the result as a pre-projected clip-space `vec4` under an **identity MVP**
(`build_projected`, `port/src/tgfx_gl.c`; the same for the dynamic path). Because the vertex shader's
`u_mvp * a_pos` is then the identity, `gl_Position`, the perspective divide, the fog factor
(`p.z/p.w`) and the depth written at every pixel are the same numbers the reference feeds the same
rasteriser.

Two things fell out of it that had to be fixed in the same step:

1. **`TEXGEN` uv.** The pre-scaled uv travels in the vertex attribute, so the draw must clear
   `u_texgen` — otherwise the shader's TEXGEN branch (which ignores the attribute) recomputes uv from
   the live lookat axes against a forced `u_texScale = 1`. The CPU path now reproduces that branch
   (`clipv_uv`, shared with the near-clip path, which had the same latent hole) and the draw clears
   the flag; the object-space path re-asserts it per draw, since a de-duped bind could otherwise
   leave the previous draw's value. Symptom before the fix: the world's pass-2 self-illumination mesh
   (flags `0xf`, TEXGEN) went `(62,52,36)` → `(28,29,25)` at the watched pixel.
2. **`TGFX_PRIM_QUADS_NDC` / `TGFX_PRIM_LINES`** already supply NDC under an identity MVP, so they are
   excluded (`ndc` flag), as is a TEXGEN *dynamic* draw (`TGfxVtxDyn` carries a colour, not a normal,
   so the CPU cannot reproduce its uv).

## Measured (one binary, EGL 640x480, `tools/golden_ab.sh --mask all`)

| scene | before (iter 60/61) | after | gate |
|---|---|---|---|
| `map` | mae 1.74 / bad_pct 2.404% **FAIL** | **mae 0.92 / bad_pct 0.978%** (max_delta 102) | still FAIL (>0.5%) |
| w0 | 1.23 / 0.190 PASS | 1.23 / 0.190 PASS | unchanged |
| w0-nohud | 1.27 / 0.190 PASS | 1.27 / 0.190 PASS | unchanged |
| pause | 0.84 / 0.008 PASS | 0.84 / 0.008 PASS | unchanged |

Full 10-scene sweep after the change (same binary, `--mask all`, the SAME numbers iter 60/61
recorded): w0 1.23/0.190, w0-nohud 1.27/0.190, w2000 0.97/0.005, w6000 0.67/0.423, w8000 1.15/0.001,
pause 0.84/0.008, sun 0.52/0.043, tint 0.45/0.004, fx6000 0.51/0.283 — **9/10 PASS, every one
unchanged to the last digit**. `map` — the only failing scene — nearly halved. That is the expected
result: a draw cannot change when both paths already agreed, so identical numbers across nine scenes
is the evidence that this is a depth-parity change and not a reshuffle.

## What the measurement REFUTED (this is the important part)

`TUROK_NATIVE_WATCH="320,300"` was extended to print the **raw 24-bit depth code** and the **applied
depth state** alongside the colour, so the tie no longer has to be inferred from a 6-digit `%.6f`:

```
#2 M101  cc=6  rm=8  fl=0000000f z24=4275317502  dst=1,1,1,0,1 glf=0x203(LEQUAL) off=0 proj=1 -> (62,52,36)
#3 D-1   cc=33 rm=13 fl=00000000 z24=4275317502  dst=1,0,1,0,2 glf=0x201(LESS)   off=0 proj=1 -> no change
```

Both draws are pre-projected (`proj=1`), both write **exactly** the same 24-bit depth, and the depth
*state* is the one the interpreter itself published for each draw (M101 `ZMODE_INTER` → `LEQUAL`,
D-1 `ZMODE_OPA` → `LESS`). Feeding identical clip floats changed nothing at this pixel — so the iter-63
conclusion that the two paths differ in *how they compute* that depth is **wrong for this pixel**, and
the tie is a genuine equality, decided by the depth *function* (`LESS`), exactly as it would be on the
reference. Yet the reference's pixel is `(112,96,68)` — D-1's colour — which means in the reference D-1
**is not depth-rejected**: either its depth is strictly nearer, or **M101 does not cover this pixel at
all** in the reference.

The second branch is now the leading candidate, because it is the one thing pre-projection did not
equalise: the interpreter also applies `gfx_adjust_x_for_aspect_ratio(x, w)`
(`gfx_pc.cpp:1460`, `(aspect_ofs*w + x) * aspect_scale / aspect_ratio`) to **x** before storing the
vertex, and the native path never has. At 640x480 that factor is ≈1 but not exactly 1 in float, so the
two paths' x can differ by an ULP — invisible in the interior of a triangle, decisive for a pixel on a
shared edge, where GL's fill rule flips. A pixel that is an edge pixel for one draw and interior for
the other turns a depth question into a coverage question.

## Next probe (named, not yet run)

Publish `aspect_ofs`/`aspect_scale` (with `gfx_current_dimensions.aspect_ratio`) from Fast3D to the
native path at each marker — the same way `MP_matrix`, lookat axes and depth state are already
published — and apply the identical x adjust inside `build_projected`/the dyn projection. It is a
no-op when the factors are exactly 1, so it cannot regress w0. Then re-run `--only map`. If the
watched pixel flips to `(112,96,68)`, the remaining ~0.98% is the same edge-coverage mechanism at
scale and the fix is complete; if it does not, the next instrument is the interpreter-side one this
harness still lacks (a GBI-arm pixel watch), which is worth building before another hypothesis.

## Lessons

1. **A `%.6f` depth print cannot resolve a tie.** Two draws 3.6e-8 apart print the same six digits and
   are *not* tied; two draws exactly equal also print the same digits. Print the buffer's raw 24-bit
   code (and compare it, not the float) before concluding "ULP" — and print the *applied depth state*
   next to it, because `LESS` vs `LEQUAL` at an exact tie is a complete explanation on its own.
2. **A fix that removes a hypothesis is still worth landing if it is measurably neutral-or-better.**
   Pre-projection halved the map residual and is pixel-identical on the other nine scenes; it is also
   the architecturally correct seam (the PICA backend already transforms on the CPU, and the near
   clipper wants the clip position). Keep the refuted hypothesis in the note so the next iteration
   does not re-derive it.
3. **When the native path starts computing something on the CPU, every uniform that encoded the
   OLD division of labour must be re-checked.** `u_texScale` and `u_uvBias` were already forced to
   neutral on the clip path; `u_texgen` was not, and it is a *branch selector*, so it silently
   re-derived uv and reverted a textured material's shading. Grep the shader for every uniform the
   path now bypasses, not just the ones it passes.
