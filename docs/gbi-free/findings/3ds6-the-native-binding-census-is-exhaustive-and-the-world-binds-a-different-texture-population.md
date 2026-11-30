---
title: "3DS-6 iter 186 — the native binding census is exhaustive, and the world binds a different texture population than the reference on the same frame"
type: finding
status: active
created: 2026-11-30
updated: 2026-11-30
source: ralph
iteration: 186
confidence: high
project: turok
tags: [gbi-free, 3ds, citro3d, native-draw, parity, 3ds-6, instrument, binding-census, texture-identity]
---

# 3DS-6 iter 186 — the native binding census is now exhaustive, and the world binds a *different texture population* than the reference on the same frame

**Iteration 186. Branch `experimental/gbi-free`. No box ticked, no default changed.** The one renderer change
is `port/src/tgfx_c3d.c`, a 3DS-only TU the PC build never compiles (`Makefile.3ds:174-177`), and it is a
**debug-only census** — the play build's pixels are provably unchanged (§1.3). This closes iter 185 §5's named
unit (lift the 15-draw cap) and performs the two-arm read it enabled. The read **refutes the "per-draw binding
is fine, the residual is sampling" hope** and names a much sharper target.

## §1 What changed (one condition, behaviour-neutral)

Iter 185 §5 found the native sample was `3 + 6 (cc=12) + 6 (cc=13)` = **15 of 32** draws, so a reference-only
hash could simply live on an unsampled native draw and the multiset diff was a population observation, not a
verdict. The fix is exactly the named one-line-class change:

1. **The `natdraw` binding line now prints for every draw of the captured frame.**
   `port/src/tgfx_c3d.c:3069` — the gate became `g_cfg_debug && s_natcen_want && matIdx <= 64` (`matIdx` is the
   1-based material index; ≤64 covers a 32-draw scene with headroom). `s_natcen_want` is the same per-frame
   re-arm iter 185 added at the frame boundary (`port/src/tgfx_c3d.c:2778` declaration, `:2811` re-arm).
2. **The noisy per-stage TEV dump stays on the small sample.** A local `int det = (s_natcen_plog < 3 ||
   (combine == 12 && …) || (combine == 13 && …))` (`port/src/tgfx_c3d.c:3071`) now gates the multi-line stage
   dump and its three counters; only the compact one-line `natdraw` census went exhaustive.
3. **Behaviour-neutral, proven by the standing pair.** Both arms of this run reproduce the *exact* standing
   md5s from iter 181/185: arm A (`native 0`) = `d1faf4ce184ad37ca05fdeff03834481`, arm B (`native
   s1,s2,s3,s4,s5,s7`) = `9a9100fa63e0bcd313c47465b5ca1a13` (see `docs/gbi-free/ab/AB-3DS.md:225`). A
   diagnostic-census broadening that moved no pixel is the correct null.

## §2 The exhaustive read (two frame-locked device boots, `warp 2000`, `capture_frame 300`, `debug 1`)

Both arms `VERDICT: BOOT_OK`; capture is a real 240×400 frame (arm A 95 888 / 96 000 non-black per iter 185;
arm B 96 000 / 96 000). The census now enumerates **all 32 native draws** — and prints them **twice**, 64
`natdraw` rows, because the Citro3D record/replay runs two replay passes per presented frame (identical mat
1..32 each pass; deduped below). Aggregate draw census, arm B: `staged=32 mats=32 draws=32 fullyOut=13
inPanel=19` (`port/src/tgfx_c3d.c:4094`).

The bytes-only identity (`thb`, FNV-1a-64 over decoded RGBA32, `port/src/tgfx_c3d.c:931`) is the one iter 184
made shared. Distinct `thb` sets on frame 300:

| population | distinct `thb` |
|---|---|
| **arm A — reference, world window** (`[gbdraw] o=2..12`, the on-screen world) | 5: `10b9d23f…`, `4bd95f5e…`, `8722d239…`, `ad1756b0…`, `e5640a42…` |
| **arm B — native, world** (`mat=1..27`) | 8: `28c215a8…`, `8722d239…`, `e5640a42…`, `fb38e716…`, `446630dd…`, `75d76b98…`, `d0199df5…`, `1f19eed1…` |
| shared (native ∩ reference world) | **2**: `8722d239…`, `e5640a42…` |
| native-only (never bound by the reference) | **6**: `28c215a8…`, `fb38e716…`, `446630dd…`, `75d76b98…`, `d0199df5…`, `1f19eed1…` |
| reference-only (never bound by the native) | **3** world: `10b9d23f…`, `4bd95f5e…`, `ad1756b0…` |

The native weapon draws `mat=29..32` (`6e80fb6a…`, `89ba4885…`, `91280d9a…`, `629b7197…`) are **all four**
shared with the reference's weapon draws (`o=15..18`). So the divergence is **specifically the world**.

**★ The hash is comparable across arms, so this is not a hash artifact.** Two world hashes and all four weapon
hashes match *exactly* between the two arms. If the two loaders hashed the same source differently (byte order,
format, palette), no hash would ever match. They do — six of them — so equal `thb` means equal decoded content
and *unequal* `thb` means genuinely different texture content bound to that draw.

**★ And the two arms operate on disjoint content: greps are 0/0.** The three reference-only world hashes
(`10b9d23f`, `4bd95f5e`, `ad1756b0`) appear **0 times** anywhere in arm B's boot log, and the six native-only
hashes (`446630dd`, `28c215a8`, `fb38e716`, …) appear **0 times** in arm A's. This is the strong form of
iter 182's "different content" split: on the same frame, same scene, the native world never binds the exact
texture bytes the reference binds for three of its five on-screen world textures.

## §3 Honest limits — what this is NOT yet

Two facts keep this a **named population divergence**, not a per-surface "the native picked the wrong texture":

1. **Ordinals are unstable** (iter 185 §4, now re-confirmed). `sCmdCount` differs across arms because the
   native path composes a different count/order of `DrawCmd`s. So `mat=k` and `o=k` are not the same surface;
   only the *multiset* is valid.
2. **The native census counts off-panel draws the reference's per-triangle clip never emits.** `fullyOut=13`
   of 32 native draws fall entirely outside the panel — the reference would not draw them, so their textures
   are legitimately absent from arm A's window. A population diff cannot tell "extra off-panel binding" from
   "wrong on-screen binding" until the census is partitioned by coverage.

So the residual is now known to be, at minimum, **a per-draw texture-binding difference**, not a filter/LOD/
sampling difference — but which of the six native-only hashes are merely off-panel and which are on-screen
substitutions (and whether the three missing reference textures correspond to native surfaces re-textured with
those six) is the next unit.

## §4 NEXT (named, one instrument + one boot)

Partition the exhaustive native census by **panel coverage** so the multiset diff is restricted to draws that
actually reach the screen — the same coverage classification the aggregate already computes
(`fullyOut`/`inPanel`, `port/src/tgfx_c3d.c:4094`). Add that per-draw flag to the `natdraw` line (the plan
already carries the data the aggregate reduces), then re-diff:
- **on-panel native set ⊇ reference on-screen set** ⇒ the six native-only hashes are all off-panel, binding is
  exonerated, and the residual returns to per-draw state/sampling (the iter-181 `uv_quant` candidate);
- **a reference on-screen texture the on-panel native set never binds** ⇒ a named missing/substituted
  binding; then join `ownmat` (`dim=WxH`, `port/src/tgfx_c3d.c` `ownmat` dump) / the native source-texture
  address against the reference's `[gbitex]` upload to decide "wrong source texture selected" vs "right source
  decoded differently."

That is again the smallest instrument change that turns the observation into a per-surface verdict. Only then
is a default changed; this iteration changed none.
