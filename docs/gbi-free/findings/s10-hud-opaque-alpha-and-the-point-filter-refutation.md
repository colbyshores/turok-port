# S10 — the staged HUD blocks drew OPAQUE (wrong combiner id), and the point-filter theory was refuted

**Iteration 81. Seam S10 (`COnScreen__Draw16BitGraphic` / `…ScaledGraphic` → `TGFX_PRIM_QUADS_NDC`).**
Two results, one landed fix and one measured refutation. The refutation matters as much as the fix: it
closed a theory the previous iteration had queued as the leading next step.

---

## 1. The bug: `TGFX_CC_MODULATERGB` is `MODULATEIA`, so alpha came from SHADE

`on16_stage()` published the staged HUD quad with

```c
mat.key.combine = (uint16_t) TGFX_CC_MODULATERGB;
```

`TGFX_CC_MODULATERGB` is the 1:1 twin of `G_CC_MODULATERGB`, and **`G_CC_MODULATERGB` is an alias of
`G_CC_MODULATEI`** — `lib/ultralib/include/PR/gbi.h:480-485`:

```c
#define G_CC_MODULATEIA         TEXEL0, 0, SHADE, 0, TEXEL0, 0, SHADE, 0
#define G_CC_MODULATEI          TEXEL0, 0, SHADE, 0, 0, 0, 0, SHADE
#define G_CC_MODULATERGB        G_CC_MODULATEI
```

So the alpha row is `(0, 0, 0, SHADE)`, i.e. **A = SHADE.a**. The 2-D verts are shaded white, so
`SHADE.a == 1.0` and **every staged block drew fully opaque** — measured on a P3 draw's corner:
native `(106,107,104)` where the reference blended at ≈0 alpha over the `(28,34,46)` background.

The reference combiner for this path is `G_CC_16RGBA_4A` (`src/PR/tengine/geometry.h:97-99`):

```
rgb = (TEXEL0 - 0) * ENV + 0
a   = (TEXEL1 - 0) * ENV + 0        <- TEXEL1 = the 4bpp I4 opacity, ENV.a = the block opacity
```

### Fix — a new port-only combine id (append-only, 1:1 table preserved)

Touching the existing `TGFX_CC_*` ↔ `geometry.h` enum pairing by *reordering* would have broken the
`_Static_assert`s and every already-landed row, so the id is **appended**:

| file | change |
|---|---|
| `src/PR/tengine/geometry.h` | `#define G_CC_MODULATERGBA__G_CC_MODULATERGBA 35` |
| `port/include/turok_gfx.h` | `TGFX_CC_MODULATERGBA` after `TGFX_CC_BLACK_PRIMALPHA_PASS2`, before `TGFX_CC_COUNT` |
| `src/PR/tengine/geometry.c` | matching `_Static_assert` + row `[G_CC_MODULATERGBA__G_CC_MODULATERGBA] = TUROK_CC(G_CC_MODULATERGBA, G_CC_MODULATERGBA)` |
| `src/PR/tengine/onscrn.c` | `mat.key.combine = (uint16_t) TGFX_CC_MODULATERGBA` |

`TUROK_CC(G_CC_MODULATERGBA, …)` is `TEXEL0,0,SHADE,0 / TEXEL0,0,SHADE,0` — alpha from **TEXEL0.a**,
which is exactly what the CPU precombine already put there (`nibble * 17 * opacity / 255`, iter 80).

### Measured effect (native-vs-native arm diff — same binary, `TUROK_NATIVE=all` vs `all − s10`)

| scene | before | after |
|---|---|---|
| `pause` | mae 3.826 / bad 8.016 % | **mae 2.590 / bad 4.131 %** (−33 % / −48 %) |
| `w0` | mae 0.626 / bad 1.495 % | **mae 0.428 / bad 0.855 %** |

Isolation check: `all` vs `all − {s12,s13,s14}` measured **mae 0.000 / 0 px** on `pause`, so the whole
delta belongs to S10 (not the RT/tint seams that also run in that scene).

---

## 2. Verify the transport, then the residual

Two cheap instruments before chasing the residual:

* **`TUROK_NATIVE_QUADLOG`** (temporary, removed after use) printed one line per `TGFX_PRIM_QUADS_NDC`
  replay. `pause` frame 150: **13 staged blocks → 13 replays**, all `cc=35`, `rm=25`. So the staged list
  is not drawn twice and the new combine id really reaches the backend (the residual is *not* plumbing).
* **Per-block census** against a fresh same-frame reference pair (the earlier numbers in this session
  were taken against a stale `/tmp` PNG set — a reminder to `--keep` the A/B pair you analyse):

| block | px > 10 | mean Δ |
|---|---|---|
| `(18,204 32x22)` life force | 2019/2816 | 60.1 |
| `(39,204 32x20)` | 2196/2560 | 60.7 |
| `(42/51/60,208 16x11)` ×3 | ~650/704 each | 62–67 |
| `(280,16 32x23)` top-right icon | 1088/2944 | 25.1 |
| `(16,16 32x32)` ammo icon | 2212/4096 | 39.2 |
| `(96/128/160/192,38 32x32)` mid row | ~3300/4096 each | 53–61 |

i.e. still ~40–60/255 mean error **per block, uniformly**, with the *shapes* matching 1:1 — a
per-pixel value error, not a placement/coverage error.

## 3. Refuted: per-draw `G_TF_POINT`

The queued hypothesis was "the reference selects the sampler per draw (`gfx_pc.cpp:2033`:
`linear_filter = (rdp.other_mode_h & (3<<G_MDSFT_TEXTFILT)) != G_TF_POINT`), and
`COnScreen__Init16BitDraw` emits `G_TF_POINT`, so our bilinear+mip sample is the residual."

**Landed the lever anyway** — `TGFX_MF_TEX_POINT` (`turok_gfx.h`, `1u<<11`), a per-bind sampler switch in
`tgfx_bind_material` (part of the material key, so it cannot leak between draws), latched from the DL in
`onscrn.c` (`Init16BitDraw` = POINT, `InitFontDraw` = BILERP) — **and it measured worse**:

| arm | `pause` gate | staged-block mean Δ |
|---|---|---|
| bilinear (default) | mae 2.42 / 4.92 % | 43.5 |
| G_TF_POINT forced (`TUROK_NATIVE_HUDPOINT=1`) | mae 2.39 / **5.54 %** | **57.5** |

So the reference samples *closer to bilinear* than to nearest on these blocks. The default stayed
bilinear; the latch + flag + `TUROK_NATIVE_HUDPOINT` A/B remain for the glyph path (`G_TF_BILERP`, not yet
migrated), and the measurement is recorded here so nobody re-derives the theory.

---

## 4. State of the S10 residual, for whoever picks it up

Not plumbing (13/13 replays, correct combine id, rect placement verified to the pixel — a ±1..3 px shift
search bottomed out at dx=dy=0). Not a global sampler filter. Candidate list, in the order the evidence
favours:

1. **Texel-source difference.** Reference RGB = RGBA16 bilinear; native RGB = *precombined* RGBA32
   bilinear. Linear ops commute, so this should be exact — unless the reference's TEXEL1 (I4) is sampled
   at a different scale than TEXEL0 (the reference loads it in its own `_gDPLoadTextureBlock_4b` at
   `onscrn.c:3197` with `line=256`, and tile 1 gets its own `gDPSetTile`/`TileSize`). A *misaligned alpha
   map* explains "shapes match but per-pixel values differ" only partly (RGB would still be right where
   alpha≈1). **Next probe: dump the precombined texels for one block (`(96,38)`, content hash in the
   `[hud]` log), then solve the composite `R = a·T + (1−a)·B` per pixel against a background-only arm.**
2. **`TGFX_RM_PASS_XLU_SURF_2D` (rm=25) blend mapping** — one blend instead of the N64's 2-cycle
   `(P·A + M·(1−A))` pairing; cheap to test by swapping the id.
3. **2-cycle shader path** (`s_cycle_2cyc`) for `cc=35`, since the reference combiner is a 2-cycle
   `16RGBA_4A` + `PASS2` pair.

## 5. Also identified this iteration (not yet fixed)

`COnScreen__Draw16BitGraphic` (`onscrn.c:3357+`) accumulates `curx` in a `UINT32` while `X` is `INT16`
(`curx = X;`), so a block staged during the pause box's slide-in produces `(float) curx == 2^32` → ndc
`2.6e7`. The GBI arm passes the same value as `int` (−32) and lands on-screen. Fix is
`(float)(INT32) curx` in both `Draw16BitGraphic` and `Draw16BitScaledGraphic`.

## 6. Files touched

`src/PR/tengine/geometry.h`, `src/PR/tengine/geometry.c`, `port/include/turok_gfx.h`,
`src/PR/tengine/onscrn.c`, `port/src/tgfx_gl.c`.
