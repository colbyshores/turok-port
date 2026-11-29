# Golden A/B report — w0 (level 1, frame 120)

Binary: `TUROK_OUT=/tmp/turok_gldbg` (release, `GFX=egl`), `TUROK_NATIVE=s1,s2`.
Reference: `w0-ref.png` (Fast3D/GBI path, same ROM/cart/settings).

| metric | value |
|---|---|
| mae (mean abs err / channel) | **11.72** |
| max_delta | 123 |
| diff_pct | 92.76 % |

`diff_pct <= 0.5 %` remains unreachable by construction (Turok's `AA`/`RA` render modes are
coverage-AA + random dither that the port does not reproduce); treat `mae`/`max_delta` as the gate.

Iteration 18 moved `mae` 11.82 -> 11.72 and lifted the blacked-out sky rectangle from R=0.0 to
R=11.1 (reference ≈ 74) by correcting the TEX_EDGE fragment rule — see
`findings/tex-edge-rule-and-sky-depth.md`. The region is still far too dark, so the remaining
error there is a second, independent cause.
