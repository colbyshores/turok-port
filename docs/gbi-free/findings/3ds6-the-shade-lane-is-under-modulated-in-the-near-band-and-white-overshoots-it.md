---
title: "3DS-6 iter 194 — the shade lane IS an owner, but only of the NEAR BAND's AC, and forcing it white overshoots the reference: native band shade compresses contrast to 0.76 of texture-only where the reference reaches 0.89"
type: finding
status: active
created: 2026-11-30
updated: 2026-11-30
source: ralph
iteration: 194
confidence: high
project: turok
tags: [gbi-free, 3ds, citro3d, native-draw, parity, 3ds-6, shade, ablation, contrast-loss, band]
---

# 3DS-6 — `nativeshade 1` is live, is band-concentrated, and overshoots: the shade's AC share is near-field only

**Iteration 194. Branch `experimental/gbi-free`. No code change: one `tools/ralph_3ds_ab.sh` run
(two boots) scored against the two standing captures.**
This executes iter 193 §5's named discriminator — "arm B + `nativeshade 1`, scored with `--by-grad`
and on the band's local-detail measure" — and it answers in the *third* branch, neither of the two
§5 named: the lever is neither inert (as `nativefogscale` was, iter 193) nor a clean win. It **moves
the band's AC past the reference** while moving the frame-wide mean the wrong way, which localises
the shade lane to the near field and retires "T2 is the shade input" as a frame-wide claim.

## §1 What was run

`tools/ralph_3ds_ab.sh --no-build --mask s1,s2,s3,s4,s5,s7 --set nativeshade=1 --baseline-b 9a9100fa
--out-dir /tmp/ab3ds_iter194 -- --by-grad --by-luma`. Frame-locked guest cfg unchanged (`warp 2000`,
`tick 0`, `fps 0`, `capture_frame 300`, `debug 1`); the tool backs the cfg up **before** it writes any
`--set` key and restores it on exit ([`../tools/ralph_3ds_ab.sh:90-91`](../tools/ralph_3ds_ab.sh)).

| arm | cfg | capture md5 | verdict |
|---|---|---|---|
| A | `native 0` (GBI/Fast3D) | **`a1541468`** — the iter-191 reference, reproduced exactly | BOOT_OK |
| B | `native s1,s2,s3,s4,s5,s7` | **`9a9100fa`** (standing, `/tmp/ab3ds_iter191/B.ppm`) | on disk |
| B′ | same mask + `nativeshade 1` | **`35c7e3f5`** | BOOT_OK |

The lever: the vertex shader replaces the computed shade with 1.0 **after** the lighting block and
keeps the alpha ([`../port/fast3d/shaders/tgfx_native.v.pica:208-218`](../port/fast3d/shaders/tgfx_native.v.pica)),
selected by `C3D_BoolUnifSet(… shade_white …)` ([`../port/src/tgfx_c3d.c:2512-2513`](../port/src/tgfx_c3d.c),
cfg at [`../port/src/config.c:283`](../port/src/config.c) / parsed [`:593`](../port/src/config.c)). The
light block it bypasses is `ambient + Σ max(0, n·l)·col`, clamped at 255
([`../port/fast3d/shaders/tgfx_native.v.pica:178-203`](../port/fast3d/shaders/tgfx_native.v.pica)).
The cfg's own comment states the two possible readings; this iteration distinguishes them.

## §2 The gate: the lever is live and it makes parity WORSE

| pair | mae | bad_pct (>10) | whole-frame luma sd A/B |
|---|---|---|---|
| A vs B (standing) | **6.0923** | 27.6052 % | 14.57 / 12.94 |
| A vs B′ (this boot) | **7.5579** | 35.8000 % | 14.57 / 13.59 |
| B vs B′ (the lever alone) | 2.6338 | 5.3250 % | 12.94 / 13.59 |

So the shade lane **is populated** (not a dead lever) and the `--baseline-b 9a9100fa` guard did not fire.
`sdB/sdA` rises 0.888 → 0.933 against A's 1.0: white shade recovers ~40 % of the frame's *whole-frame*
luma-sd deficit (`(13.59−12.94)/(14.57−12.94) = 0.40`) — yet `mae` worsens by 1.47. **Contrast is not
the only thing the shade carries**: `--by-luma` shows the lever lifts dark pixels hardest
(`+10.46` mean in the 0–24 bucket vs the standing `+8.44`; bright bucket `136.59→95.81`,
`−40.78` vs `−44.19`, i.e. only `+3.4` recovered of a `44` deficit). A frame-wide DC lift bought with a
small AC gain is a net loss on this gate.

## §3 The find: the lever's AC effect is BAND-ONLY, and there it *overshoots*

Same three arms, `--region 0,0,40,400` (the near band, 16 000 px) and `--region 40,0,240,400` (the rest):

| region | A vs B mae | A vs B′ mae | sd A / B / B′ | B→B′ sd |
|---|---|---|---|---|
| band `x<40` | 11.01 | **13.88** | 17.1 / 14.6 / **19.2** | ×1.31 |
| rest `x≥40` | 5.11 | 6.29 | 12.0 / 11.6 / 11.4 | ×0.98 |

`--by-grad` on B vs B′ in the band shows the overshoot bucket by bucket (`sdB/sdA` = the lever's
gain per reference-gradient bucket): **1.006, 1.128, 1.371, 1.383, 1.317, 1.282** — every bucket ≥ 1,
peaking at ×1.38. In the rest of the frame the same lever prints 0.915, 0.991, 1.092, 1.078, 1.064,
1.211 with a *mean* lift of `+2.6`…`+3.2` (a DC shift, not an AC one).

Read as a compression of a texture-only control, using the white-shade arm as that control:

| region | texture-only (B′) | *native* shade | *reference* shade |
|---|---|---|---|
| band | 19.2 | **14.6 → 0.76×** | **17.1 → 0.89×** |
| rest | 11.4 | 11.6 → 1.02× | 12.0 → 1.05× |

**The native shade is ~1.2× more compressive than the reference's in the near band, and identical to it
elsewhere.** That is the same region and the same direction as iter 193's **T2** ("a contrast/detail
loss of ≈0.5× the reference's local gradient, present with the fog stage removed") — but iter 193 read
T2 as *frame-wide* because it measured local detail over the whole frame. It is not frame-wide in the
shade lane; the frame-wide contrast loss iter 191 fitted (`B = 0.71A + 21.4`) has a different owner.

## §4 What this retires, keeps and promotes

- **Retired: "T2 is the shade input" as a frame-wide statement.** The lever's AC effect in the rest of
  the frame is a null on sd (×0.98) with a DC lift that hurts the gate. Whatever attenuates detail out
  there is not this lane.
- **Retired: the cfg comment's second branch.** It said "if `sdB/sdA` stays ~0.85 at an unchanged `mae`
  profile the owner sits downstream of the shade". The band's ratio moved 0.854 → 1.12 (**crossing
  1.0**) and `mae` moved by 2.87 — so the first branch holds: **the owner is the shade computation.**
- **Kept (and now the live hypothesis): the shade VALUE in the near band is too flat/low**, not its
  plumbing. The combiner-side levers have each already been spent and each moved the frame the wrong
  way by much more: `nativeshadeprev` (`cc=12` cycle 1 `SHADE→PREV`) 6.0475 → 13.5811
  ([`../port/src/config.c:201-230`](../port/src/config.c)), `nativeaprimshade` likewise reference-shaped.
  A wrong *operand source* costs ~7 mae; a wrong *value* costs ~1.5 — the size of the two failures
  already tells you which one is broken.
- **Promoted: one named mechanism with two candidate vertices**, both inside the block at
  [`../port/fast3d/shaders/tgfx_native.v.pica:184-203`](../port/fast3d/shaders/tgfx_native.v.pica):
  (i) the **interpolated normal** `r3` the two dot products consume (decoded from the same `Vtx` the
  reference reads — but through the native mesh's own attribute stride/offset), or (ii) the **lights
  uniform pair** (`lights[0]` ambient + `lights[1..4]`/`[5..8]`) the native record path fills.
  A band-only, draw-class-independent deficit that scales with the shade's own dynamic range is what a
  *normal* error looks like (the near band is the geometry most oblique to the light, so a normal
  error is largest exactly there); an ambient/light-colour error would be frame-wide.

## §5 Next unit (named, one instrument + one boot)

Print, at record time for the band's draws only, the shade's two **inputs** side by side with the value
they produce — extend the `natcov` family ([`../port/src/tgfx_c3d.c:4412-4447`](../port/src/tgfx_c3d.c))
with, for the first 3 vertices of each on-panel draw: the decoded normal (3 components), the ambient
(`lights[0]`) and the four `lights[k·8+5..8]` colours, plus the resulting shade. Then compute the same
three vertices' shade on the CPU from the reference's own `gfx_sp_vertex` term
([`../port/fast3d/gfx_pc.cpp:1736-1771`](../port/fast3d/gfx_pc.cpp)) and print both numbers on the one
line. Identical normals + identical lights + a different result ⇒ the shader's arithmetic (PICA operand
order / clamp) is the owner. Different normals ⇒ the native mesh's attribute decode is the owner and the
fix lives in `tgfx_c3d`'s mesh build, not the shader.

Caveat to carry into that boot: **arm A has no white-shade control**, so §3's 0.89× for the reference
is inferred from the shared texture-only arm, not measured. If the next instrument shows identical
shade values on both arms, that inference is what is wrong, not the arms — and the control to build is
`nativeshade 1` **plus** an equivalent reference-side shade override.

## §6 Divergence recorded alongside (a stale citation already in the tree)

The shader's shade block says it mirrors "gfx_sp_vertex, term for term
([`gfx_pc.cpp:1541-1554`](../port/fast3d/gfx_pc.cpp))"
([`../port/fast3d/shaders/tgfx_native.v.pica:179-181`](../port/fast3d/shaders/tgfx_native.v.pica)). At this
revision those lines are the tail of `gfx_sp_matrix`; the shade term is at
[`../port/fast3d/gfx_pc.cpp:1736-1771`](../port/fast3d/gfx_pc.cpp), inside `gfx_sp_vertex` which starts at
[`:1694`](../port/fast3d/gfx_pc.cpp). The shader's *description* of the term is still accurate — only its
pointer drifted — so §5 uses the corrected range and the .pica comment is left untouched (editing the shader
for a comment would invalidate the assembled program's byte identity for no measurement gain; it is worth
fixing on the next turn that rebuilds the 3DS target anyway).

While there: the reference accumulates on an **`int` accumulator** (`int r = ambient; … r += intensity *
col;`), so every light's contribution truncates toward zero before the clamp, whereas the native shader
accumulates in float and clamps once. With up to three lights that is a systematic ≤3/255 (≈1.2 %) *reference*
loss — the opposite sign to the measured band deficit (native flatter), so it is not this iteration's
mechanism, but it is a real term-at-a-time divergence that the §5 instrument will show up directly.
