# P1 `map` residual: the sampler levers were create-time (dead), and the minified alpha is the difference

**Status:** open (P1 acceptance still gated on `map`), but the alpha-input question from iter 91 is now
narrowed to ONE mechanism with a measured, positive result.

## 1. The instrument was lying (third instance of a known defect class)

iter 91's named next step was "force `GL_NEAREST`/no-mip on the world path and watch the edge
population". The levers already existed — `TUROK_NATIVE_MAGFILTER` and `TUROK_NATIVE_MINFILTER_OFF`,
written at **texture-create** time (`port/src/tgfx_gl.c` `tgfx_tex_create`, ~`:939-941`). Measured on the
pre-change binary:

| arm (`map`, mask=all) | mae | bad_pct | max_delta | diff_pct |
|---|---|---|---|---|
| baseline | 0.77 | 0.6784 | 102.00 | 47.4248 |
| `TUROK_NATIVE_MAGFILTER=nearest` | 0.77 | 0.6784 | 102.00 | 47.4248 |
| `TUROK_NATIVE_MINFILTER_OFF=1` | 0.77 | 0.6784 | 102.00 | 47.4248 |
| both | 0.77 | 0.6784 | 102.00 | 47.4248 |
| same levers on `w2000` | 0.97 | 0.0055 | 59.00 | 62.7324 (identical to its baseline) |

Four arms identical to 4 decimals, `max_delta` and `diff_pct` included, on two scenes. A **control lever
read in the shader uniform path** — `TUROK_NATIVE_EDGEREF=0.0` — moved the same scene
(`w2000` bad_pct 0.0055 → 0.0296, `max_delta` 59 → 65) in a single run, so the environment *does* reach the
binary and the shader. **Conclusion: the sampler levers could not move.**

Cause: `tgfx_bind_material` re-establishes **both** filters from the material key on **every draw**
(`port/src/tgfx_gl.c:1471-1480`: `TGFX_MF_TEX_POINT` → `GL_NEAREST` both, else `GL_LINEAR_MIPMAP_LINEAR`
+ `GL_LINEAR`). A `glTexParameteri` issued once at create time is therefore overwritten before the first
draw of that texture. GL sampler state is per-texture-object, but it is written at *bind* time — the create
site is simply the wrong `time` to set it.

This is the third "lever that cannot move" in this port (after the HUD point-sampler and the
`TGFX_MF_CULL_BACK` bit that was published and never consumed, iter 90). **A negative measurement from a
lever must be preceded by a positive control that proves the lever can move something.**

**Fix (landed):** the levers move to the site that owns the state — `tgfx_bind_material`, right after the
per-draw filter choice, as `native_mag_point()` / `native_min_off()` / `native_mip_bias()`
(`port/src/tgfx_gl.c:140-165`, applied at `:1482-1487`). Each announces itself on stderr when armed, so a
run that silently ignores the lever is now visible. `TUROK_NATIVE_MIPBIAS=<float>` was added in the same
place (`glTexParameterf(GL_TEXTURE_LOD_BIAS)`) as the direct probe of the remaining hypothesis. All
defaults are inert: the shipped sampler is unchanged.

## 2. With a live lever, the answer is: the MINIFIED sample is what differs

Same binary, `map`, mask=all (gate mae ≤ 2.0, bad_pct ≤ 0.5 %):

| arm | mae | bad_pct | max_delta | diff_pct | verdict |
|---|---|---|---|---|---|
| baseline (bilinear + mip chain) | 0.77 | 0.6781 | 102.00 | 47.4196 | FAIL |
| `MAGFILTER=nearest` (magnification only) | 2.58 | 0.7549 | 102.00 | 78.6051 | FAIL |
| **`MINFILTER_OFF=1` (minification point, no mip)** | **1.14** | **0.3405** | 108.00 | 52.5706 | **PASS** |
| both | 2.97 | 0.4212 | 108.00 | 83.9678 | FAIL |

Reading:

- Magnification is **not** the axis (nearest magnification is 3.3× worse — the residual is not a
  magnified-surface issue, and it re-confirms iter 91's `MAGFILTER` dead end with a now-honest instrument).
- **Killing the mip chain on the minified side takes `map` under the gate for the first time** (0.6781 % →
  0.3405 %). So on the failing `cc=13` cutout pixels the two arms disagree because their `TEXEL0.a` comes
  out of a *minified* sample whose mip level/kernel differs — exactly the mechanism iter 88 opened for the
  TEXGEN path and iter 91 localized to `c.a`.

This is NOT yet a fix. `GL_NEAREST` minification aliases every slanted surface in the game; it passes the
gate by removing detail from both the metric and the image. What it establishes is that the residual is
**one mechanism** (mip/minification of the alpha), not a coverage rule, a geometry difference, or a
combiner difference.

## 3. What this rules out, cheaply

- **Anisotropy is not the difference.** The reference's `current_anisotropy_level`
  (`port/fast3d/gfx_opengl.cpp:65`) is a file-scope static that **nothing ever sets** — no `set_anisotropy`
  call exists outside the RAPI table — so `glTexParameterf(GL_TEXTURE_MAX_ANISOTROPY, 0)` at `:792` clamps
  to the GL minimum 1.0, i.e. anisotropy is disabled on the reference too. Both arms are isotropic.
- **The N64 `tex_max_lod` is not the explanation either, in the direction one would hope:**
  `rdp.tex_max_lod` is written by `gfx_sp_texture` (`port/fast3d/gfx_pc.cpp:2594`) and **never read**, so
  the reference's own sampler always uses the full mip chain — the same `GL_LINEAR_MIPMAP_LINEAR`.
  (Latent, and worth knowing independently: the GBI arm ignores the game's per-draw max-LOD.)
- **`TGFX_TF_IA8`/`I8` alpha**: `tgfx_gl.c:949-950` uploads those formats as `GL_R8`, whose `.a` is 1.0 —
  which would defeat the coverage test outright. No caller creates those formats today (every texture goes
  through `textload.c:333` / `onscrn.c:3172` as `TGFX_TF_RGBA32`), so it is latent, not the cause. Worth a
  guard before any future IA8 upload.

## 4. Next probe (named, one capture each)

The two arms now differ only in *which* mip level the minified fragment resolved to, or in that level's
content. Decide between those with the reference arm made mip-less too:
`gfx_set_mipmap_filter(MIPMAP_DISABLED)` (`port/fast3d/gfx_pc.cpp:4205`, `gfx_opengl.cpp:782`) behind an env
lever, so both arms sample level 0 — if the two no-mip arms then agree to the baseline mae, the chain
*content* is the residual; if they still disagree, it is the level *selection*, and `TUROK_NATIVE_MIPBIAS`
sweeps it directly (`-1..+1` in 0.25 steps, one capture each).

## References

- Lever site: `port/src/tgfx_gl.c:140-165` (helpers), `:1471-1487` (per-draw application, the owner of the
  state), create-time site `:939-941` (now redundant, kept for defence in depth).
- Reference sampler: `port/fast3d/gfx_opengl.cpp:774-796` (`set_sampler_parameters`),
  `:67`/`:782-783` (`current_mipmap_filter_mode`), `:65`/`:792` (anisotropy static, never set).
- Reference max-LOD plumbing (write-only): `port/fast3d/gfx_pc.cpp:201`, `:2594`.
- Prior art in this port: iter 88 `p1-texgen-uv-floor-is-a-missing-65536-and-its-half-texel-bias.md`,
  iter 90 `p1-cull-back-is-published-and-never-consumed.md`,
  iter 91 `p1-map-residual-edge-threshold-is-correct-and-the-alpha-is-what-differs.md`.
- Vault pattern applied: `50-tooling/a-check-whose-threshold-is-orders-of-magnitude-from-its-value-is-unreachable-not-passing.md`
  (generalized here: a *lever* whose effect is structurally zero reports a false negative) and
  `30-architecture/patterns/a-byte-identical-pair-falsifies-nothing-unless-the-arms-render-differently.md`
  (the positive control that separated "lever dead" from "hypothesis wrong").
