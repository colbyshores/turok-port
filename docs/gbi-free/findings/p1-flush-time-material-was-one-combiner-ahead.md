# P1 — the flush-time material publish was one combiner AHEAD (instrument defect, fixed); the `map` pixel's owner is the *same* draw in both arms

**Status:** instrument seam landed, build green, gate unchanged (`mae 0.9255`, `bad_pct 0.9775 %`).
This turn moved no pixels by design — it fixed the *probe* and retired two readings that the probe had produced.

**Lever added:** `gb_material_snapshot()` (`port/fast3d/gfx_pc.cpp`, called from `gfx_sp_tri1` when
`buf_vbo_num_tri == 0`), replacing the flush-time publish block.

---

## 1. The defect (code-read, then measured)

Iter 67 published the flush's material identity from inside `gfx_flush()`:

```c
g_gbiflush_cc   = prev_combiner->second.shader_id0;   /* gfx_pc.cpp:506 */
g_gbiflush_cm   = rdp.combine_mode;
g_gbiflush_prim = rdp.prim_color … ;                  /* … */
```

But `gfx_sp_tri1` updates that state **before** it flushes the previous batch:

```c
struct ShaderProgram* prg = comb->prg[tm];                                    /* :2042  new combiner */
if (!rendering_state.valid || prg != rendering_state.shader_program) {
    gfx_flush();                       /* :2047  flushes the OLD batch …            */
    gfx_rapi->load_shader(prg);        /* … after `prev_combiner` already moved to the NEW one */
```

`gfx_lookup_or_create_color_combiner(key)` at `:1967` sets `prev_combiner` to the **new** key, so a
flush caused by a combine/shader change reports the *next* material against the *current* triangles.
Because Turok walks its combiner table section-by-section, almost every batch boundary in the world
pass is exactly such a change — i.e. the defect fired constantly, not occasionally.

**Measured, same binary/config/scene, the 3rd paint at `(320,385)` (`map`, frame 200, 640×480):**

| | printed `prim` | printed tile |
|---|---|---|
| before (flush-time publish) | `prim=ffffff96` | `16x16 fmt=0401 bytes=256` |
| after (batch-time snapshot)  | `prim=e3f517ff` | `32x32 fmt=0200 bytes=512` |

and the native arm's mesh 101 row prints `prim=e3f517ff`, `tex=51(32x32 …)`.
So the pre-fix row named a **different draw** (the S7 α-150 shadow, `s7`'s `ffffff96`), which is exactly
the reading iter 67 wrote down and iter 68 half-retracted ("the two arms were landing different draws").
The fix makes the rows comparable, and they *are* the same draw.

## 2. Reading retired #1 — the cycle type is equal in both arms

`g_gbiflush_cyc` (added iter 74, `gfx_pc.cpp:516`) and the native `s_cycle_2cyc` now speak one
vocabulary. At the owning draw **both arms print `cyc=1` = `G_CYC_2CYCLE`**.

That kills the strongest remaining theory behind the ~1.76× colour ratio: "the native evaluates the
pass-2 combiner (`TEXEL0*SHADE`/`TEXEL0*PRIM`) twice because it thinks the draw is 2-cycle while the
reference is 1-cycle". A `SHADE`-ratio double-modulation would need unequal cycle types, and they are
equal. Both arms evaluate both cycles.

## 3. Reading retired #2 — the owner is one draw, not two

Row-aligned (same binary, same env, `TUROK_FPS=0 TUROK_TICK_FPS=0`, deterministic) the two arms agree on
the first two paints and diverge only at the third:

| paint | reference (`TUROK_GBI_WATCH`) | native (`TUROK_NATIVE_WATCH`) |
|---|---|---|
| #1 | 2 tris, z=1.0 → `(74,90,123)` | mesh 97 → `(74,90,123)` (Δ0) |
| #2 | 36 tris, z=0.995616555 → `(20,24,23)` | mesh 152, z=0.995617 → `(20,25,23)` (Δ1) |
| #3 | 9 tris, z=0.995311439, prim `e3f517ff`, 32×32 → **`(106,90,62)`** | mesh 101, z=0.995311, prim `e3f517ff`, 32×32 → **`(62,51,34)`** |

Same draw, same depth (to six digits), same primitive colour, same tile dimensions — different colour,
ratio **0.55–0.59** per channel. So the residual is inside one draw's evaluation (texel/shade/combiner
half), **not** a coverage or winner flip between two draws, and not the transform (positions already
pre-projected).

## 4. The remaining blocker, stated precisely

`ccid` still prints `-1`, and the reason is now visible in the data:

* `ref#2 cm = 0x001ff1fffef93fff` → cycle-0 rgb fields `(15,15,31,7)` (all-ones: `K5`,`K5`,`—`,`NOISE`),
  which is not a row of the game's table.
* `ref#1 cm = 0x009ffe4f020a2d12` → cycle-0 *is* row-valid: `(TEXEL1,TEXEL0,LOD_FRACTION,TEXEL0)` +
  alpha `(TEXEL1,TEXEL0,0,TEXEL0)` = `G_CC_TRILERP` verbatim (`lib/ultralib/include/PR/gbi.h:520`), but
  its cycle-1 half (`cm>>28`) does not decode either.

`gfx_pc`'s decode (`:3464-3467`) and libultra's pack (`lib/ultralib/include/PR/gbi.h:3045-3059`) were checked field-by-field and
agree, so this is not a mis-decode of a well-formed word. Two candidates remain:

1. **A batch may hold more than one combine.** A combine change only flushes when it changes the
   *shader program*: `gfx_sp_tri1` flushes on `prg != rendering_state.shader_program` (`:2047`), not on
   `key != rendering_state.key`. Two table rows that resolve to the same program (e.g. differing only in
   alpha selectors, which `cc_options` clears when `!use_alpha`, `:1963`) batch together, and a
   batch-level snapshot can only name the first of them.
2. The game emits something other than the 16 table selectors for the pass-2 half (`*__G_CC_PASS2` rows),
   i.e. the table row and the emitted word are not 1:1 for those entries.

**Next instrument (not this turn): attribute at TRIANGLE granularity** — store
`ColorCombinerKey::combine_mode` per queued triangle in a parallel byte/word array and have the watch
report the covering triangle's own key (the watch already walks per-triangle in
`gfx_opengl_draw_triangles`), plus a per-batch histogram when a batch holds >1 distinct key. That turns
"which row is this draw" from an inference into a lookup, and it costs one `uint64_t` per queued tri.

## 5. Honest accounting

* No rendering code changed; `map` is still `mae 0.9255` / `bad_pct 0.9775 %`. The gate did not move.
* Two hypotheses are now **refuted by measurement** (cycle-type mismatch; two different draws on the
  pixel) rather than by argument. Both had surviving "explanations" that a probe row *seemed* to support.
* The lesson generalises beyond this port: **a probe that publishes interpreter state at flush time is
  reading the state of the NEXT batch** whenever the batch boundary was caused by a state change. Any
  publish must be taken at the earliest moment the batch's inputs are final (batch start), and the probe
  should print *which* granularity it is attributing at.
