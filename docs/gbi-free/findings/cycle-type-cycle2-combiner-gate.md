---
title: "The native combiner must honour the draw's CYCLE TYPE (Fast3D emits cycle 2 only when 2-cycle)"
type: finding
status: active
created: 2026-11-29
updated: 2026-11-29
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free]
---
# The native combiner must honour the draw's CYCLE TYPE

## Finding
Every material row in `g_turok_cc_selectors` carries **16** selectors: cycle 1 (4 rgb + 4 alpha) *and*
cycle 2 (4 rgb + 4 alpha). The native GL shader evaluated **both** cycles unconditionally. The
interpreter does not: `gfx_opengl.cpp:504` generates `for (int c = 0; c < (cc_features.opt_2cyc ? 2 : 1); c++)`,
and `opt_2cyc` comes from `other_mode_h`'s cycle-type field (`gfx_pc.cpp:1858`). Turok's *world* display
list is **1-cycle** (`src/PR/tengine/dlists.c:42` `gsDPSetCycleType(G_CYC_1CYCLE)`; the 2-cycle line in
`CEngineApp__SetupDraw` is commented out), so for every world section the reference evaluates cycle 1
**only** and then `WRAP(-0.51, 1.51)` + clamp.

That is not a cosmetic detail: `G_CC_PASS2` (`0,0,0,COMBINED` — identity) is what most rows use as their
second half, but mode 12 `G_CC_TRILERP__G_CC_MODULATERGB2` uses `G_CC_MODULATERGB2 = G_CC_MODULATEI2`
(= `TEXEL0*SHADE`, **not** identity), and mode 12 is a real world mode (staged record #8 / mesh 7 at warp 0,
`cc=12 rm=9 fl=0x5` — see `residual-localized-to-one-staged-record.md`). Evaluating cycle 2 there multiplies
the cycle-1 result by shade a second time. Fast3D also wraps **between** cycles only (`if (c == 0)`).

Fix: publish the interpreter's own expression at the S2 marker and gate cycle 2 in the shader.

## Evidence
- `port/fast3d/gfx_opengl.cpp:504` — `for (int c = 0; c < (cc_features.opt_2cyc ? 2 : 1); c++)`; the
  `WRAP(texel, -1.01, 1.01)` is `if (c == 0)`, the final `WRAP(-0.51, 1.51)` + clamp are after the loop.
- `port/fast3d/gfx_pc.cpp:1858` — `use_2cyc = (rdp.other_mode_h & (3U<<G_MDSFT_CYCLETYPE)) == G_CYC_2CYCLE`.
- `src/PR/tengine/dlists.c:42` — the world base list sets `G_CYC_1CYCLE`.
- `lib/ultralib/include/PR/gbi.h:535/538` — `G_CC_PASS2` is identity, `G_CC_MODULATERGB2 = G_CC_MODULATEI2`.
- Code: `port/src/tgfx_gl.c` (`u_2cyc` + the `if (u_2cyc == 1)` gate, `tgfx_set_cycle_2cyc`),
  `port/fast3d/gfx_pc.cpp` (publish), `port/include/turok_gfx.h` (HAL decl), `port/src/tgfx_c3d.c` (stub).
- **Measured**: `tools/golden_ab.sh --mask s1,s2 --only w0,w2000,w6000` on a fresh EGL build gives
  **w0 `mae 4.81` / `max_delta 87`, w2000 `3.63` / `55`, w6000 `4.01` / `202` — identical to the pre-change
  baseline**. So on these three scenes the gate is *inert*, which means the visible staged draws are
  either flagged 2-cycle or have identity cycle 2; the rule is kept because it is the interpreter's own
  rule (same standing as the `G_FOG` and blend-derived fog gates), not because it moved a number.

## Applies to
S2 (and any other Fast3D→native port that copies a 16-selector / 2-cycle combiner table). The general rule:
**a combiner table is a 2-cycle table; the draw decides how many cycles run.** A native evaluator that
always runs both is silently wrong for 1-cycle draws whose second cycle is not PASS2 — and Turok's world
is entirely 1-cycle.

## Implications
Open check for the next turn: a per-draw **cycle-type census** (`TUROK_NATIVE_2CYCLOG`) showing how many
staged world draws are 2-cycle, so "inert" can be attributed to *data* (all 2-cycle / identity cycle 2)
rather than to the publish never firing. If the census shows 1-cycle mode-12 draws that own pixels, the
gate should have moved `mae` and the attribution of the w0 band in
`residual-localized-to-one-staged-record.md` needs re-testing.
