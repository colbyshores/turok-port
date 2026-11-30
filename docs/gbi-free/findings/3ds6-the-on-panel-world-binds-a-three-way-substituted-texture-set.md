---
title: "3DS-6 iter 187 — partition the binding census by PANEL COVERAGE: the off-panel half is exonerated, the on-panel world is a three-way texture SUBSTITUTION that preserves draw order"
type: finding
status: active
created: 2026-12-05
updated: 2026-12-05
source: ralph
iteration: 187
confidence: high
project: turok
tags: [gbi-free, 3ds, citro3d, native-draw, parity, 3ds-6, instrument, binding-census, coverage, texture-identity]
---

# 3DS-6 — the on-panel world binds a *substituted* texture set, in the same order

**Iteration 187. Branch `experimental/gbi-free`. No box ticked, no default changed.** One 3DS-only TU
(`port/src/tgfx_c3d.c`) gains one debug line plus one return bit; the shipped frame is proven byte-identical
(§1.3). This closes iter 186 §4's named unit (partition the exhaustive native census by panel coverage) and
**answers it in the harder of the two branches it named**: the on-panel native set does *not* contain the
reference's on-screen set — three of the reference's five on-screen world textures never reach an on-panel
native draw, and the native arm instead binds three different contents at the *same positions in the draw
order*. So the residual is a per-surface content divergence, and the next question is no longer "is the
binding different" but "which arm is binding the wrong side of it".

## §1 What changed (one return bit + one line, behaviour-neutral)

1. **`c3d_census_draw` now reports coverage to its caller.** It already computed `IN_PANEL` (at least one
   projected vertex inside the clip cube) for the aggregate `census` line's `fullyOut`/`inPanel` split
   ([`port/src/tgfx_c3d.c:3519`](../port/src/tgfx_c3d.c)); the return word gained **bit 3** (`8`), so a caller
   can classify its own draw without re-walking the vertices
   ([`port/src/tgfx_c3d.c:3529`](../port/src/tgfx_c3d.c)).
2. **A new `natcov` line, one per staged draw of the censused frame**
   ([`port/src/tgfx_c3d.c:4394-4432`](../port/src/tgfx_c3d.c)): the per-frame draw ordinal `d=`, the material
   index, **`pan=`**, the existing `band`/`vm`/`str` classes, the projected NDC bbox, the bytes-only content
   identity `thb` (iter 184's shared FNV), and `cc`. It is emitted at **record** time, not beside the
   replay-time `natdraw` line, because that is where the draw's material, projection and identity coexist
   *and* because a material index can be re-used by two staged draws — a field on the retained material would
   keep only the last one's coverage. Gated `s_natcen_want && didx <= 64` (the same frame re-arm iter 185
   added at the frame boundary, [`port/src/tgfx_c3d.c:2811`](../port/src/tgfx_c3d.c)), so `debug 1` only.
3. **Pixel-neutral, proven on the standing pair.** Both arms of this run reproduce the *exact* md5s of
   iter 185/186: arm A (`native 0`) `d1faf4ce184ad37ca05fdeff03834481`, arm B (`native s1,s2,s3,s4,s5,s7`)
   `9a9100fa63e0bcd313c47465b5ca1a13` (`docs/gbi-free/ab/AB-3DS.md`). A census that moved no pixel is the
   correct null for an instrument change.

## §2 The read — and first, a completeness check the previous read did not do

Two frame-locked device boots, `warp 2000`, `tick 0`, `fps 0`, `capture_frame 300`, `debug 1`, both
`VERDICT: BOOT_OK`, both captures a real 240×400 frame (96 000 non-black arm B; arm A 95 888).

**Arm B (native), `natcov` at `f=300`:** 32 rows, 19 `pan=1` / 13 `pan=0` — matching the aggregate
`census … fullyOut=13 inPanel=19` exactly, so the per-draw classification and the frame aggregate agree.
Distinct `thb` **restricted to on-panel world draws** (`mat=1..27`): **5** —
`28c215a8`, `446630dd`, `8722d239`, `e5640a42`, `fb38e716`. The 13 fully-off-panel draws contribute **3**
further distinct contents (`1f19eed1`, `75d76b98`, `d0199df5`) plus repeats of `446630dd`.

**Arm A (reference, `native 0`), `[gbdraw]` at `f=300`:** the reference's on-screen world is
`o=2..12` = 11 batches over **5** distinct contents — `4bd95f5e`, `8722d239`, `e5640a42`, `10b9d23f`,
`ad1756b0`. (The remaining rows are the untextured `o=1`, the sky `o=13` `2f71caea`, the four weapon draws
`o=15..18` — all four shared with the native arm — and the 2-D/HUD `o=19..24`.)

**★ Truncation check (this is the trap here, and it is cheap to close).** The reference's `[gbdraw]` print is
capped at 24 lines per frame ([`port/fast3d/gfx_citro3d.cpp:2011`](../port/fast3d/gfx_citro3d.cpp)), so "the
reference's world set" is only a *set* if the cap did not bite. Frame 300 printed **23** rows for **23** recorded
cmds — the total comes from an independent uncapped counter, `natfogref f=300 … of 23 fast3d cmds`
([`port/src/tgfx_c3d.c:4076`](../port/src/tgfx_c3d.c)) — so the census is complete on this frame, not a
truncated sample. (Vault: `30-architecture/patterns/a-capped-diagnostic-print-is-not-the-event-count.md` — a
capped print is a floor, and the tell is a count sitting just under the cap.)

## §3 The result: a 3↔3 substitution that PRESERVES draw order

Iter 186 §3.2 named the possibility that the native arm's "extra" contents were merely off-panel draws the
reference never emits. Partitioned, that is **half true and half refuted**:

| iter 186's 6 "native-only" hashes | coverage | verdict |
|---|---|---|
| `1f19eed1`, `75d76b98`, `d0199df5` | `pan=0` (fully off-panel) | **exonerated** — the reference's per-triangle clip never emits them; not residual |
| `28c215a8`, `446630dd`, `fb38e716` | `pan=1` | **the divergence** — bound to an on-screen draw the reference does not share |

And the three reference-only world contents (`4bd95f5e`, `10b9d23f`, `ad1756b0`) are, by the same logic,
*missing* from the native arm's on-panel population. So the on-panel read is exactly iter 186 §4's second
branch: **a named substituted binding**, not an off-panel artifact.

**The substitution is order-preserving, and that is the load-bearing part.** Taking each arm's sequence of
*first appearances* (reference batches `o=2..12` in order; native on-panel draws by ascending `mat`), the two
lists line up one-for-one under a single bijection:

| slot | reference (on-screen world, arm A) | native (on-panel world, arm B) |
|---|---|---|
| 1 | `4bd95f5e` | `28c215a8` |
| 2 | `8722d239` | `8722d239`  ← **shared** |
| 3 | `e5640a42` | `e5640a42`  ← **shared** |
| 4 | `10b9d23f` | `fb38e716` |
| 5 | `ad1756b0` | `446630dd` |

and the full sequences agree beyond first appearance too, up to the repeat structure that batching is free to
change: the native arm stages 27 world sections where Fast3D merges runs of same-state sections into 11
batches, so the same content appears a different number of times (native repeats `446630dd` on five on-panel
draws, the reference repeats `ad1756b0` on four batches) while the **order and the two shared positions do not
move**.

**This is not a binding-order bug.** A lag, a stale handle or an off-by-one in the texture-event latch would
*permute* the reference's contents, so the native set would still be a permutation of the reference set. Here
the sets are **disjoint on three of five entries** and the order is preserved — the two arms agree on *which
section takes which slot in the sequence*, and disagree on *what the three substituted textures are*.

## §4 The engine's texture-event stream is identical, so this is not "different sections"

The engine-side change census (`[gbitex]`, [`src/PR/tengine/textload.c:439`](../src/PR/tengine/textload.c))
fires on the engine's own `loadBitmap || loadPalette` decision — code **both** arms run — and prints a token
that hashes the format, dims, bitmap/palette indices and the first 4 bytes of each block.

Diffing the two boots' token streams: **753 tokens identical**, and the only difference is 18 tokens that arm B
logged *after* its capture (later frames; arm A's run stopped at the capture). So up to and through the captured
frame the two arms walked **the same texture-set sequence with the same source indices** — the divergence in §3
cannot be "the native arm drew different geometry or a different section order", because the shared, arm-
independent witness says the decode *events* are the same.

So the residual lives in the **binding/decoding of the same event** — the reference binds a texture it obtained
through its own importer, the native arm binds one produced by `turokNativeDecodeTexture` +
`tgfx_tex_create` ([`src/PR/tengine/textload.c:207`](../src/PR/tengine/textload.c) → content-hash dedup), and for
three world textures those two products differ.

## §5 Honest limits — what this does NOT decide

1. **Which arm is wrong is not decided, and the magnitude says the pairs are near-identical.** The standing row
   is `mae 6.0475` with a 0.83 coarse gain; three of five on-screen world textures being *visibly different
   images* would be far more than 6 luma. So the substitution pairs are almost certainly **variants of one
   image** — a different quantisation (5→8 vs v*255/31), a different palette entry, or a mip/level — not three
   unrelated textures. §4's event-stream identity makes a *stale* one-sided binding the other live candidate:
   the reference caches uploads by cart-cache **source address** (`sTexSrcAddr`,
   [`port/fast3d/gfx_citro3d.cpp:1632`](../port/fast3d/gfx_citro3d.cpp)) while the native path keys by **content
   hash**, so a relocated/re-used cart address can be served a stale upload on the reference side only.
2. **Ordinals are still not comparable** (iter 185 §4). This is an *ordered-population* argument, not a per-draw
   identity: the bijection in §3 is a reading of two sequences, and the next instrument must attach a stable
   source identity to each line to make it a per-draw statement.
3. **Mandarine, not hardware.** Iteration tool only; the parity verdict still needs the real 3DS.

## §6 NEXT (named, one instrument + one boot)

Give both arms a **per-channel byte summary of the bound texture** so the three pairs can be priced without a
second axis of guessing. The reference already computes it — `[gbitx] … r= g= b= a=` are the per-channel byte
sums of the decoded RGBA32 ([`port/fast3d/gfx_citro3d.cpp:1596`](../port/fast3d/gfx_citro3d.cpp)) — and the
native side has the decoded bytes in hand at `c3d_bytes_hash`
([`port/src/tgfx_c3d.c:931`](../port/src/tgfx_c3d.c)). Put the same four sums on `natcov`, then:

- **the pair's sums agree within a few LSB per channel** ⇒ the two arms decode the *same image differently
  quantised*; the residual is a quantiser, and which arm is closer to the cart's stored format decides it (the
  native decoder's `v*255/31` 5→8 expansion is the named suspect,
  [`src/PR/tengine/textload.c:204`](../src/PR/tengine/textload.c));
- **the sums differ materially** ⇒ a genuinely different image reaches the draw, and the follow-up is the
  staleness question of §5.1: print the reference's cached source address beside `thb` and compare it with the
  engine's live texture-set block for that section.

Either outcome converts this population observation into a named mechanism, and only then is a default changed.
This iteration changed none.

## §7 Playbook

**"Partition a population before pricing it, and prove the partition's own census is complete."** Iter 186 had
a correct multiset (6 native-only / 3 reference-only hashes) and could not act on it, because 13 of 32 native
draws cannot produce a fragment; one return bit and one line split the population and the ambiguity evaporated.
Two habits are what made this iteration cheap and trustworthy: (a) **cross-check the census against an
independent uncapped counter** before treating its rows as a set — the reference's per-draw print is capped at
24 and this frame recorded 23, which is exactly the shape that *looks* complete and is worth 30 seconds to
prove; (b) **compare ordered sequences, not just sets** — the 3↔3 disjointness could be read as "three random
wrong bindings", but lining the sequences up shows a single bijection that preserves position, which excludes
the entire binding-order family (lag, stale handle, off-by-one) in one line of arithmetic.
