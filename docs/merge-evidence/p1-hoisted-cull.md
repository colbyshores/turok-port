# Item 1 HOISTED SECTION CULL — taken (supersedes p1-early-reject.md)

Measured 2026-12-11 on `perf/p1`, host `GFX=egl` release build
(`TUROK_OUT=/tmp/kilo/out_p1c GFX=egl bash tools/build_port.sh`). Baseline binary
`/tmp/kilo/out_base/turok`. **No appliance was touched**: every number below is host, and the device
effect is a model, labelled as such.

This supersedes `docs/merge-evidence/p1-early-reject.md`. That refutation was wrong on two counts,
both supplied by the adversarial review and confirmed here in the code:

1. It treated the culled section's material as load-bearing. It is not. The cull test runs inside
   `turok_native_stage_impl` (`port/src/tgfx_common.c:1777`), which is *after* the slow path decoded
   the texture (`CTextureLoader__LoadTexture`, `src/PR/tengine/textload.c:634`) and built the
   material (`turokMaterialFromSection`, `src/PR/tengine/geometry.c:869`) — but the cull test needs
   neither: it reads the mesh's object-space AABB, the MP and four aspect fields of the draw state.
   So the test can run before both, and does.
2. Its "not capturing" split was mislabelled: `g_p1_cap` tracked only the WORLD-RETAIN capture
   (`s_ret != NULL`), while `turokSectNote` runs on every slow-path stage and `tgfx_native_staged_get`
   accepts CULLED records. The conclusion drawn from that split — that the material must be built
   because a capture reads it back — held for the retain capture and *not* for the SECTION-FAST one.
   The implementation honours the half that is true: it never defers while a retain capture is in
   flight.

## 1. What was built

Knowledge base: Obsidian MCP was used. `10-projects/turok/findings/native-texture-seam.md` supplied
the decode's ownership and dedupe contract (the decode is gated by the engine's own texture cache and
the handle is owned by the texture-set cart entry), and
`30-architecture/patterns/a-draw-call-is-a-bundle-of-sensors-a-triangle-that-skips-it-skips-all-of-them.md`
supplied the recipe applied in §1 — list every writer inside the bypassed function and preserve them
as one contract, which is why the request, the mode mirrors and the light publish are kept while only
the decode and the material build are skipped. Cognee `recall` was not consulted for this change.

The frustum test is hoisted to just before the texture decode on the slow path, and a culled section
stores a **deferred-material SECTION-FAST slot**: the mesh, the render/combine/geometry-mode mirrors
and the cart entry, with `mat`/`tex` left unbuilt. The material is built on the frame the section is
next visible, by the slow path, through the code that always built it.

`port/src/tgfx_common.c`

* `tgfx_native_pretest_culled(TGfxMesh)` — runs the existing `turok_native_mesh_culled` with the
  cached MP (`turok_native_mtx_get_mp`, so the later stage fetch is a memcpy) and the frame draw
  state. Returns 0 when the mesh would not be staged at all (not selected, no bounds, `sectcull` off),
  leaving those sections on the normal path.
* `tgfx_native_stage_state_pre(m, mat, st, pretest)` — stages with the hoisted verdict; the test is
  not run again. `tgfx_native_stage_state` passes `-1` and behaves exactly as before.
* `TUROK_P1VERIFY` — host-only falsification: when a hoisted verdict is supplied, the in-stage test is
  run anyway and any disagreement is printed, with the total reported at exit (a zero line, because an
  absent line is not a zero).

`src/PR/tengine/geometry.c`

* `CGeometry__DrawSectionSlow`: `defer` is set before `CTextureLoader__LoadTexture` and the decode is
  skipped; the material build is skipped; the stage uses the hoisted verdict. Everything else in the
  body runs unchanged — the request, `GetTextureInfo`, the render/combine/geometry-mode tree, the
  prim/env colour captures, the alpha-compare reset, `turokSectNote`.
* SECTION-FAST gains slot **kind 3** (deferred): captured without a material or texture hash and with
  `multi = 0` (nothing texture-dependent is retained, so an animated set does not re-capture per
  animation frame). On replay it re-runs the hoisted test *before touching any mirror*; still culled
  it stages the placeholder, back in view it misses so the slow path decodes, builds and re-captures
  as kind 1.
* A kind-3 slot never answers a call made inside a WORLD-RETAIN capture (`s_ret`), and the slow path
  never defers while one is in flight: `turokRetainSect` reads the material back out of the record, so
  a deferred record would either poison the retain slot (`vol = 2`) or drop the section from it.
* `TUROK_P1DEFER=0` turns the whole thing off in the same binary, for a layout-controlled A/B.

Side effects preserved for a culled section, as required: `CTextureLoader__RequestTextureSet` (which
is what does the cart-cache `ResetAge`), the render/combine/geometry-mode mirrors
(`current_render_mode`, `current_combine_mode`, `s_native_staged_rm`), prim/env colours, the
alpha-compare state, the slot's `ce`/`ce_addr` and the replay's `CCacheEntry__ResetAge` +
`CTextureLoader__InvalidateTextureCache`, and the light publish (`turok_native_publish_lights` still
runs in the culled branch, so the coefficient cache advances exactly as before). Skipping
`CTextureLoader__LoadTexture` wholesale — rather than its decode half — is deliberate: its
`rp_current_textureset`/`currentBitmap`/`currentPalette` statics and `g_turok_native_tex` form one
invariant, and skipping the whole call keeps it intact.

## 2. Why the hoisted verdict is the same verdict

One test, one place: `tgfx_native_pretest_culled` calls the same `turok_native_mesh_culled` with the
same plane mask (3DS stereo drops the x planes, a warp zoom below 1 drops x and y — the same code),
the same cached MP and the same draw state. The test reads exactly `arat`, `afb`, `ao`, `asc` from the
draw state; `tgfx_drawstate_apply_rendermode`, which the stage call applies to its copy, writes only
`df`, `du`, `dc`, `zm`. Nothing between the two sites writes the matrix stack (`CGeometry__DrawSectionSlow`
issues no `gSPMatrix`) or the frame draw state, and the mesh handle is fixed at section decompress
(`geometry.c:3264`). So the inputs are identical and the verdicts cannot differ — and `TUROK_P1VERIFY`
checks it rather than trusting it: **0 divergences** across every gate run below.

## 3. Gate results

| # | gate | result |
|---|---|---|
| 1 | goldens, candidate vs baseline binary | **16/16 byte-identical** (`/tmp/kilo/g_base` vs `/tmp/kilo/g_cand`; only MANIFEST.md differs). The committed `docs/gbi-free/golden/` set is stale in this environment — a fresh baseline capture differs from it — so the gate was scored candidate-vs-baseline-binary, as the other branches did. |
| 2 | staging identity, same binary | **IDENTICAL** on warps 7999, 2252, 4008, 2000, 4002, 8491 (393–397 frames each), `TUROK_P1DEFER=1` vs `=0` in one binary, with `TUROK_STAGEHASH=canon`. Raw `TUROK_STAGEHASH` **differs**, and the difference was localised field by field: on drawn records only `mat.tex`/`mat.tex1` differ (e.g. handle 16 vs 12 for the same mesh, every other field equal) — texture handles are allocation positions and decoding fewer textures moves them, the same unsoundness that makes cross-binary `stagehash_ab.sh` unusable here. `canon` hashes texture content instead and is the sound form. |
| 3 | `TUROK_STATETRACE` | **IDENTICAL** on the same six warps (11 970–55 320 lines each). |
| 4 | `TUROK_SECT_CHECK` / `TUROK_RETAIN_CHECK` | **0 mismatches**. 4002/fake7: `calls=48588 hit=42650 miss=2783 cap=48588 mismatch=0 deferred=26159`, `retain calls=7168 hit=4988 mismatch=0`. Turning run 4002/fake12: `calls=38232 hit=31657 miss=6575 mismatch=0 deferred=6412`, retain `mismatch=0`. |
| 5 | culled-then-visible builds the right material | **9/9 byte-identical** captures (warps 4002, 8491, 2000 at frames 200/300/400, `TUROK_FAKEINPUT=12` turning). Non-vacuous: that run deferred 6412 captures. |
| 6 | `TUROK_FPS=120 TUROK_TICK_FPS=30` | renders, exit 0, capture written, warps 4002 and 8491. |
| 7 | `tools/gbi_census.sh` / `tools/check_no_fast3d.sh` | **CLEAN** / **PASS**. |
| 8 | ARM build + release gate | `make -f Makefile.3ds BUILD=build_3ds_p1 all` builds; the ARM11 alignment gate prints **PASS**; packaging stops at the untracked `bannertool`, as expected. All `_Static_assert`s hold (clean compile). |
| 9 | work avoided, dd2 | see below. |

## 4. Work avoided (drawdist 2, 600 frames, same binary, `TUROK_P1DEFER` 1 vs 0)

`[drawstats]` is identical between the two arms at every warp/input — same `draws`, same `culled` —
so the same set of sections is culled and only the work per culled section changed.

| warp / input | LoadTexture calls | decodes | deferred captures |
|---|---|---|---|
| 8491 fake 7 | 15016 → **8063** (−46.3 %) | 7642 → **4793** (−37.3 %) | 5737 |
| 8491 fake 0 | 51783 → **49062** (−5.3 %) | 41286 → **39501** (−4.3 %) | 3146 |
| 4002 fake 7 | 23438 → **12618** (−46.2 %) | 15294 → **8510** (−44.4 %) | 10553 |
| 4002 fake 0 | 100 → **58** (−42.0 %) | 77 → **43** (−44.2 %) | 53 |

Each deferred capture also skips one `turokMaterialFromSection` (which contains three float divides
for `tex_scale_s/t` — expensive on ARM11): 11.5/frame at 8491 fake 7, 21.1/frame at 4002 fake 7,
over the 500 steady frames.

Host wall-clock for 600 frames at 8491 / fake 7 / dd2, best of three: 1.022 s → **0.984 s**, i.e.
≈ 0.063 ms/frame on x86 with an EGL backend, where the decode is a fast identity decode and much of
the frame is GL-bound.

**Modelled device effect, not measured.** The audit puts `CTextureLoader__LoadTexture` at 4.0 % ≈
1.3 ms/frame at 8491 / dd2 (`docs/perf/HOTPATH_AUDIT_2026-12.md` §2). Applying the measured −46 %
call reduction to that bucket gives ≈ 0.6 ms/frame modelled at that warp, plus the material-build
share of `DrawSectionSlow`'s 2.7 ms for the ~11.5 deferred sections/frame. Treat 0.5–0.8 ms/frame as
the modelled range at 8491 / fake 7 / dd2 and expect less at fake 0 (−5 % of calls). This is an
instruction-count argument, not an appliance measurement.

## 5. What is NOT proven

* **No device measurement.** The Old 3DS effect is modelled from the audit's host profile share. The
  appliance was not touched. A paired A/B on the harness is the only thing that will settle it, and
  the modelled 0.5–0.8 ms is above the 0.12–0.14 ms paired-A/B noise floor, so it should be resolvable.
* **The E2 outlier (744 culled sections/frame at 8491 / fake 0) is still unexplained.** This change
  reduces the cost of exactly that shape (a burst of culled first-encounters) by 46 % of the texture
  calls, but it does not explain why the device produced such a burst, and the host never reproduces
  it (median 195, max 238 at that warp/input).
* **The 3DS-only replay-time stereo x cull is untouched and still host-invisible.** Records it flips
  to CULLED at replay were staged with a full material and are not deferred; that residual culled work
  remains, and cannot be reached from stage time.
* **`stagehash` no longer covers a culled record's material.** It already excluded the culled record's
  lights; the material joined it, because a deferred culled record legitimately carries a zeroed
  material where an in-stage-culled one carries the real one. Nothing reads either: the only two
  readers of a staged material are `turokRetainSect` (never active on a deferred record) and
  `turokSectNote` (which stores it as the placeholder). If a future consumer ever reads a culled
  record's material, this is the line to revisit.

## Appendix — instruments added

* `TUROK_P1VERIFY` — hoisted-vs-in-stage cull divergence oracle (host), prints a zero line at exit.
* `TUROK_P1DEFER=0` — disables the deferral in the same binary, for layout-controlled A/B.
* `TUROK_STAGEHASH=canon` — hashes texture content instead of the handle, making the stagehash sound
  across runs where the decoded-texture set changes.
* `[sectfast] ... deferred=N` — count of deferred captures.
* `[texdec] LoadTexture calls=N decodes=M` (`TUROK_TEX_CENSUS`, host) — the decode load.
