# 3DS A/B — the device leg of the GBI-free parity gate

One row per `tools/ralph_3ds_ab.sh` run. **Arm A is `native 0` (the GBI/Fast3D reference);
arm B is the native path.** `mae` is the verdict number (tools/ppm_ab.py), `bad_pct` is its
companion; `diff_pct`/max_delta are diagnostics. Every row carries both PPM md5s because a
capture's FILENAME has never reliably identified its arm (iter 158 §1).

| when | arm B | frame | mae | bad_pct | md5 A | md5 B |
|---|---|---|---|---|---|---|
| 2026-11-30T02:43Z | `native s1,s2,s3,s4,s5,s7` | 300 | 6.0475 | 27.3927 % | d1faf4ce | fea50491 |
| 2026-11-30T02:55Z | `native s1,s2,s3,s4,s5,s7` | 300 | 6.0475 | 27.3927 % | d1faf4ce | fea50491 |
| 2026-11-30T03:23Z | `native s1,s2,s3,s4,s5,s7` | 300 | 6.0475 | 27.3875 % | d1faf4ce | 9a9100fa |
| 2026-11-30T04:37Z | `native s1,s2,s3,s4,s5,s7` | 300 | 6.0475 | 27.3875 % | d1faf4ce | 9a9100fa |
| 2026-11-30T07:58Z | `native s1,s2,s3,s4,s5,s7` (iter 178: +`sub=`/`ref=` census fields) | 300 | 6.0475 | 27.3875 % | d1faf4ce | 9a9100fa |
| 2026-11-30T10:26Z | `native s1,s2,s3,s4,s5,s7` (iter 191: pre-fix A md5 `d1faf4ce` scored 6.0475 on the same B `9a9100fa`) | 300 | 6.0923 | 27.6052 % | a1541468 | 9a9100fa |

Two manual boots (iter 161, `ralph_emu_check.sh --no-build --capture-out`, guest cfg
`warp 2000 / debug 1 / capture_frame 300`): arm B `native s1,s2,s3,s4,s5,s7` and arm A `native 0`.
Both arms reproduced their md5s **after a full `make -f Makefile.3ds` rebuild**, so the row is also a
rebuild-determinism check. The new per-frame line `natfogref` (the Fast3D arm's own fog-channel
population) is `f=300 pervertex=0 perdraw=0 hw=2 fogged=2 of 8 fast3d cmds` in arm B: the world is
the 32 native draws and the Fast3D arm is left with 8 cmds, so arm B has **no in-frame reference for
the world draws at all** (see findings/3ds6-the-world-is-the-mask-and-the-fog-gate-agrees.md).

iter 162 scored a **third arm on the B side** rather than a new A/B pair: B′ = `native s1,s2,s3,s4,s5,s7` +
`nativefog 0` (the fog stage ablated), re-captured on the current build to retire the 21-iteration gap to
iter 139's copy of that arm. A `d1faf4ce…`, B `9a9100fa…` (the standing default arm), B′ `4db069ea…`
(`/tmp/iter162_fog0.ppm`); B′ against A is `mae 14.1958`, against iter 139's B′ `14.1942` (+0.0016). Per-region
A↔B / A↔B′ with `tools/ppm_ab.py --partition`: stripe 8.06 / 9.31, interior 1.32 / 13.31, top band 9.04 /
15.99, bottom band 9.11 / 18.57 — every region worse without the stage, so the stage is **load-bearing** and
`nativefogpre` (the placement arm) was **not** indicated. Guest cfg restored; the run's only other effect is
`docs/gbi-free/findings/3ds6-the-fog-stage-is-required-in-every-region-and-the-interior-is-native-after-all.md`.

iter 165 spent the boot on a **third arm on the B side**, not a new A/B pair: B″ = the standing arm
(`native s1,s2,s3,s4,s5,s7`) **+ `nativefogwinv 1`**, i.e. the reference's behind-camera reciprocal rule
reproduced in the native fog lane.

| when | arm B | frame | mae | bad_pct | md5 A | md5 B |
|---|---|---|---|---|---|---|
| 2026-11-30T05:02Z | `native s1,…,s7` + `nativefogwinv 1` | 300 | 8.4878 | 39.2823 % | d1faf4ce | 6ce5371a |

**Verdict: the lever loses and ships OFF.** Against the standing arm (A `d1faf4ce…` = `iter161_A.ppm`,
B `9a9100fa…` = `iter160_B.ppm`, `mae 6.0475`) every named region got worse — stripe 8.06 → 13.92, interior
1.32 → 1.31, top band 9.04 → 11.48, bottom band 9.11 → 11.76 — and the band it was predicted to fix moved
further from the reference than any other. The B″↔B pair isolates the rule from everything else: `mae 4.4045`,
44.8 % of pixels moved, **interior 88.1 % bit-identical with max delta 1** (the two spellings' rounding), so the
whole difference is the 1.3 % of vertices the rule touches (3 of 32 straddling draws, from the same boot's
`census`/`natnear` lines). Detail and the retraction:
`docs/gbi-free/findings/3ds6-the-behind-camera-fog-rule-is-real-and-the-band-is-not-fog.md`.
Guest cfg restored byte-for-byte after the run; the shipped default arm's source path is unchanged instruction
for instruction, so the standing `mae 6.0475` row is still the one a play build reproduces.

iter 167 booted the **half-texel centre convention** lever (`nativeuvbias`, tenths of a texel, folded into the
per-material `uvx` bias) as a third arm on the B side, at +0.5 texel. The tool's own row (relocated here from the
file tail so it sits with its narrative):

| when | arm B | frame | mae | bad_pct | md5 A | md5 B |
|---|---|---|---|---|---|---|
| 2026-11-30T05:26Z | `native s1,s2,s3,s4,s5,s7` + `nativeuvbias=5` | 300 | 6.0715 | 27.7708 % | d1faf4ce | 93bfe6d4 |

**Verdict: the axis is real but the residual is not on it.** Against the standing arm (A `d1faf4ce…`, B
`9a9100fa…`, `mae 6.0475`) the arm is *worse* on the verdict and flat-to-worse in all four named regions
(stripe 8.06 → 8.16, interior 1.32 → 1.32, top band 9.04 → 9.10, bottom band 9.11 → 9.10) — so the shipped
convention is at its optimum and no sub-texel shift of the sampling grid is indicated. The B↔B′ pair is what makes
that decisive: moving one arm half a texel is worth `mae 2.6858` against itself with **74.4 % of pixels moved**,
yet means agree to 0.0–0.2 per channel and `sd` agrees to three significant digits in every region
(`10.1/10.1`, `4.9/4.9`, `11.7/11.7`, `15.2/15.2`). A translation is distribution-preserving, which both bounds
the residual's uv-position component at ≲0.03 texel and refutes iter 166 §5's "position raises `sd`" mechanism
(the band's `sdB/sdA > 1` must be a *multiplicative* lane). Detail:
`docs/gbi-free/findings/3ds6-the-half-texel-convention-is-at-its-optimum-and-a-position-shift-cannot-raise-variance.md`.
The lever ships **default 0 and gated on `!= 0`** (byte-identical when unarmed); guest cfg restored byte-for-byte
after the run.
| 2026-11-30T06:12Z | `native s1,s2,s3,s4,s5,s7 + nativeshadeprev=1` | 300 | 13.5811 | 54.3458 % | d1faf4ce | 556473a3 |
| 2026-11-30T06:13Z | `native s1,s2,s3,s4,s5,s7 + nativeaprimshade=1` | 300 | 6.0452 | 27.4312 % | d1faf4ce | e2530520 |

## iter 169 — the two register-source levers (both refuted)

Named by `findings/3ds6-the-band-owner-const-lane-is-unused-and-the-difference-is-the-cycle-1-shade-operand.md`
§5. Two separate frame-locked pairs, same arm-A md5 as the standing arm (`d1faf4ce…`) — the reference arm is
reproducible across boots, which is what makes the comparison legitimate.

| when | arm B | frame | mae | bad_pct | md5 A | md5 B |
|---|---|---|---|---|---|---|
| 2026-11-30T06:31Z | `native s1,s2,s3,s4,s5,s7` + `nativeshadeprev=1` | 300 | **13.5811** | 54.3458 % | d1faf4ce | 556473a3 |
| 2026-11-30T06:34Z | `native s1,s2,s3,s4,s5,s7` + `nativeaprimshade=1` | 300 | **6.0452** | 27.4312 % | d1faf4ce | e2530520 |

**Verdict: neither register lane is the residual.** `nativeshadeprev` is a *global darkening* (stripe
8.06→22.81, interior 1.32→2.24, top 9.04→17.82, bottom 9.11→18.39; region means drop) — so the reference's
cycle-1 `SHADE` operand is the interpolated shade, not the cycle-0 result, and its per-draw chain selector
(`gfx_citro3d.cpp:2151-2177`) picks `envS` for a varying second input, i.e. exactly the register the native
planner already uses. `nativeaprimshade` is *inert* (6.0475→6.0452, interior 1.32→1.31, the other three regions
within 0.01) — the cc=13 alpha PRIM population is too small to appear in `mae`. Detail:
`docs/gbi-free/findings/3ds6-both-register-source-lanes-are-refuted-so-the-residual-is-the-texel-value.md`.
Both levers ship **default 0 and skip their substitution entirely when 0** (byte-identical when unarmed); guest
cfg restored byte-for-byte after each run.

## iter 170 — the texture census pair (no mae row: diagnostic-only, no render change)

Named by `findings/3ds6-both-register-source-lanes-are-refuted-so-the-residual-is-the-texel-value.md` §5. The
unit adds a per-channel RGBA byte census to each arm — native `[nattx]` at `port/src/tgfx_c3d.c:923`, reference
`[gbitx]` at `port/fast3d/gfx_citro3d.cpp:1567` — and reads the two boot logs rather than the captures. Both
arms are still run frame-locked so their texture populations are taken at the same frame; the md5s are recorded
because they are the proof the census lines are inert.

| when | arm | frame | md5 | `[gbitx]` | `[nattx]` | distinct world contents |
|---|---|---|---|---|---|---|
| 2026-11-30T06:52Z | A `native 0` | 300 | d1faf4ce184ad37ca05fdeff03834481 | 39 (28 distinct) | 2 (init only) | 11 |
| 2026-11-30T06:54Z | B `native s1,s2,s3,s4,s5,s7` | 300 | 9a9100fa63e0bcd313c47465b5ca1a13 | 21 (17 distinct) | 36 | 33 |

**Verdict: same bytes, same lane, different population.** Every content the two arms share is byte-identical
per channel (`A-only = 0` in every dimension class except the non-POT 32×42 sprite class; 25 of arm A's 28
distinct contents appear in arm B — 17 through its reference uploader, 9 through native creates, one in both —
all to the digit), and the two packers are the same code (`c3d_tile_order` ≡
`sTileOrder`, `c3d_rgba_to_abgr` ≡ `rgba_to_abgr`). But the native arm creates 24 more distinct world contents
at the same locked frame, so the arms do not agree on *which* textures are live — a scene-content question the
next unit instruments at the texture-change EVENT. Detail:
`docs/gbi-free/findings/3ds6-the-uploaded-texel-bytes-and-the-pica-lane-are-identical.md`.
Guest cfg restored byte-for-byte after the pair (backup taken before any arm was set).

## iter 171 — the engine-side texture-event census pair (no render change; retracts iter 170 §4)

Named by `findings/3ds6-the-uploaded-texel-bytes-and-the-pica-lane-are-identical.md` §4. `[gbitex]` sits at
`src/PR/tengine/textload.c:431-441`, inside the `if (loadBitmap || loadPalette)` branch — i.e. on the
engine's own texture-change DECISION, which both arms execute, so it can compare the two arms' *content*
where `[nattx]`/`[gbitx]` compare two different populations (create-at-the-event vs upload-at-the-draw).
The standing capture md5s reproduce on both arms, which is the proof the line is inert.

| when | arm B | frame | mae | bad_pct | md5 A | md5 B |
|---|---|---|---|---|---|---|
| 2026-11-30T07:12Z | `native s1,s2,s3,s4,s5,s7` | 300 | 6.0475 | 27.3875 % | d1faf4ce | 9a9100fa |

**Verdict: same scene in both arms, so the residual is shading and iter 170 §4 is retracted.** The pair is
not the result — the *logs* are: B's 751 `[gbitex]` lines are byte-equal to A's at every position (token AND
cumulative hash), and the frame-locked `MEM frame=` heartbeats agree exactly (A and B both at `i=`
46 / 1120 / 2200 / 3280 / 4360 for frames 0/60/120/180/240) — ~18 texture changes per frame, same sections,
same order. A's extra 56 lines are post-capture run tail (the process keeps running until the harness kills
it: A logged 881 lines total vs B's 4733), which is post-capture noise, not an arm difference. Detail and the
retraction: `docs/gbi-free/findings/3ds6-the-engine-texture-event-stream-is-identical-so-the-arms-draw-the-same-content.md`.
Guest cfg restored byte-for-byte (`md5 2f7c616b…` before and after each arm).

## iter 172 — the reference's own fog-lane population, on the arm that can show it

Named by `ab/AB-3DS.md`'s iter-161 note ("arm B has no in-frame reference for the world draws at all"). The unit
moves `natfogref` out of `c3d_census_report` (which returns early when a frame staged no native draw, i.e. always
in arm A) and adds a per-draw `[gbreffog]` line. **No `mae` row**: the boot pair exists to read two censuses, and
both captures reproduce their standing md5s — which is the proof the two new debug lines are render-inert.

| when | arm | `native` | frame | md5 | census at f=300 |
|---|---|---|---|---|---|
| 2026-11-30T08:05Z | A (reference) | `0` | 300 | d1faf4ce184ad37ca05fdeff03834481 | `natfogref pervertex=12 perdraw=3 hw=2 fogged=15 of 23` |
| 2026-11-30T08:07Z | B (native) | `s1,s2,s3,s4,s5,s7` | 300 | 9a9100fa63e0bcd313c47465b5ca1a13 | `natfogc pervertex=32 perdraw=0 off=0 of 32`; `natfogref hw=2 fogged=2 of 8` |

**Verdict: the gates disagree, on a named and enumerable population.** On the same frame the reference fogs 3 of
its 15 world draws **per-draw**; the native planner takes that branch 0 times in 32 draws. `[gbreffog]` names the
three (`id=d000d00001080108`, `au=1 ash=1 bl=1 te=1 th=1`) as `G_CC_ROB_LIGHTED_TEXTURE` = native **cc=13**, and
the native counterparts in the same frame are `mat 3`/`mat 4` (`cc=13 blend=1 at=1/192`, `fog=1 au=1 as=0`). The
cause is the reference's `alphaUsesShade` firing on the alpha pipe's `INPUT_1`, which is PRIMITIVE there, not
SHADE — so it drops to a flat factor and reads shade.a where the N64 reads PRIM.a. **The native arm is the
faithful side of both.** Detail:
`docs/gbi-free/findings/3ds6-the-fog-lane-populations-disagree-and-the-reference-is-the-approximating-arm.md`.
Guest cfg restored byte-for-byte (`md5 2f7c616b…` before and after each arm).
| 2026-11-30T06:55Z | `native s1,s2,s3,s4,s5,s7 + nativefogref=1 + nativeaprimshade=1` | 300 | 6.0611 | 27.4354 % | d1faf4ce | 68014ba2 |
| 2026-11-30T07:01Z | `native s1,s2,s3,s4,s5,s7 + nativefogref=1` | 300 | 6.0611 | 27.4354 % | d1faf4ce | 68014ba2 |
| 2026-11-30T07:03Z | `native s1,s2,s3,s4,s5,s7 + nativefogref=1` | 300 | 6.0611 | 27.4354 % | d1faf4ce | 68014ba2 |

iter 174 booted the standing lever arm (`nativefogref=1`) **twice** to read a new frame-locked census, so the
file tail holds two run rows for the same arm; both reproduce `A d1faf4ce…` / `B 68014ba2…` / `mae 6.0611` to the
digit, which is the proof the two new debug lines (`natfogspread`, `natfogd`) are render-inert. The row below is
the comparison that made the lane's *effect size* a number — **B′ ↔ B, i.e. the lever against the standing native
arm**, not against the GBI reference, so `A` in this table is the standing native capture:

| when | arm B | frame | mae | bad_pct | md5 A (= standing native) | md5 B |
|---|---|---|---|---|---|---|
| 2026-11-30T09:10Z | `native s1,s2,s3,s4,s5,s7` + `nativefogref=1` | 300 | 0.0238 | 0.0031 % | 9a9100fa | 68014ba2 |

**Verdict: the per-draw fog lane is real but its on-screen population is 0.88 % of the frame.** The pair moves
844 px (`diff_pct 0.8792 %`) by 2.7 luma per changed channel-sample, and `--cells 10` puts the entire difference
in two 24-px cells of the **top row** (`x ∈ [96,144)` −1.1 luma, `[144,192)` −0.4) — every other cell in the frame
is unchanged to the printed precision. That is the number that retires the fog lane against a `bad_pct 27.39 %`
residual. The census that produced it: `natfogspread f=300 perdraw=4 le1=1 le4=0 le16=0 le32=0 gt32=3 max=255`
with `natfogd ord=3 alpha=127 spread=72 nv=48`, `ord=4 alpha=117 spread=123 nv=96`,
`ord=28 alpha=128 spread=255 nv=6`, `ord=32 alpha=0 spread=0 nv=6` — i.e. the one sub-1/255 draw is the *fog-free*
one (`alpha=0`), so the bucket is vacuous rather than value-neutral. Detail:
`docs/gbi-free/findings/3ds6-the-per-draw-fog-ramp-is-real-and-the-lane-touches-0-88-percent-of-the-frame.md`.
Guest cfg restored byte-for-byte (`md5 2f7c616b…` before and after each arm).

### iter 175 — the stripe owner census (debug-only; both captures byte-identical to standing)

Frame-locked pair, `warp 2000`, `capture_frame 300`, mask `native s1,s2,s3,s4,s5,s7`, `BOOT_OK`.

| arm | cfg | capture md5 |
|---|---|---|
| A (Fast3D ref) | `native 0` | `d1faf4ce184ad37ca05fdeff03834481` (standing) |
| B (native) | `native s1,s2,s3,s4,s5,s7` + new stripe census | `9a9100fa63e0bcd313c47465b5ca1a13` (standing) |

`mae 6.0475`, `bad_pct 27.3875 %` — **unchanged**: the census writes boot-log text only, so B is byte-identical
to every native capture since iter 160. New population lines (one boot): `stripec f=300 stripe=11 of 32 native
draws`; the eight `striped` owners are all `cc=12`/`cc=13` (mats 2,5,6,8,9,16 / 4,29) — the same family as the
interior and both edge bands, so the four residual regions are one whole-world shading mechanism, not four.
Detail: `docs/gbi-free/findings/3ds6-the-stripe-owners-are-the-same-world-combiner-family-as-the-bands.md`.
Guest cfg carried `debug 1` + the standing mask; the run used the existing guest cfg unchanged.

### iter 176 — the cross-leg control: the SAME mask costs 0.95 mae on the validated GL leg

Not a device row — a **PC row**, run because every number above uses a seven-seam mask while every PC acceptance
number in `AB-REPORT.md` used `--mask all`. Question: is the 6.05 the native arm, or is it the hole in the mask?
Binary `GFX=egl TUROK_OUT=/tmp/iter176_egl tools/build_port.sh` (HEAD, rc=0), `w0` + `w2000` = the two scenes with
device numbers. Verbatim report: [`iter176-pc-narrow-mask.md`](iter176-pc-narrow-mask.md).

| scene | arm B mask | mae | bad_pct | max_delta | diff_pct |
|---|---|---|---|---|---|
| w0 | `s1,s2,s3,s4,s5,s7` (**the device arm**) | **0.90** | 0.0000 % | 18.00 | 47.8630 % |
| w0 | `all` | 0.91 | 0.0000 % | 18.00 | 48.4326 % |
| w2000 | `s1,s2,s3,s4,s5,s7` (**the device arm**) | **0.95** | 0.0000 % | 12.93 | 61.1650 % |
| w2000 | `all` | 0.95 | 0.0000 % | 12.93 | 62.2048 % |

**Verdict: the mask is not the mechanism.** The un-migrated seams (S6, S8-S14) are worth **≤0.01 mae** and
**1.03 pp of `diff_pct`** on these two scenes, so a seven-seam mask cannot be the source of a 6-mae residual; and
because the *same* engine-side bridge (mesh, material key, prim/env fold, texture decode) realises at <1 luma when
consumed by `tgfx_gl.c`, the plan is exonerated too. `mae 6.0475` is produced by the Citro3D half alone —
`port/src/tgfx_c3d.c` and/or `port/fast3d/gfx_citro3d.cpp` — which is a two-file, offline-decidable space
(`tools/cc_const_compare.py`). Side effect: `AB-REPORT.md` was regenerated from that HEAD build (`mask=all`,
16/16 PASS, worst `mae 1.14`); a first pass with the stale `/tmp/turok_golden_build/turok` read
`pause 0.73 / map 0.32`, i.e. the *binary* was the variable, not the tree. Detail:
`docs/gbi-free/findings/3ds6-the-mask-is-not-the-mechanism-the-same-material-key-realises-at-0-95-on-gl.md`.
| 2026-11-30T08:30Z | `native s1,s2,s3,s4,s5,s7 + nativepoint=1` | 300 | 6.0475 | 27.3875 % | d1faf4ce | 9a9100fa |
| 2026-11-30T08:31Z | `native s1,s2,s3,s4,s5,s7 + nativemip=1` | 300 | 5.9146 | 26.5135 % | d1faf4ce | dd1afda8 |

### iter 181 — two sampling levers, both `BOOT_OK`, one INERT and one worth 2.2 %

Frame-locked pair (`warp 2000`, `capture_frame 300`, mask `native s1,s2,s3,s4,s5,s7`, `/tmp/iter181`,
`/tmp/iter181m`; rows above are the tool's own, guest cfg restored byte-for-byte between arms).

| arm B′ | B′ vs the standing native B | reading |
|---|---|---|
| + `nativepoint 1` | **byte-identical** (`9a9100fa…`) | **the lever never executed**: `pt=0` on 32/32 world materials — `TGFX_MF_TEX_POINT` has one publisher and it is the HUD path (`onscrn.c:3675`) |
| + `nativemip 1` | `mae 6.0475 → 5.9146`, `bad_pct 27.3875 → 26.5135 %` | the LOD ceiling is real and owns **2.2 %** of the residual |

**Verdict: the sampling family is measured dead in both members**, and iter 180's hp-ratio `0.611` attenuation is
retracted as a filter/LOD effect while standing as an observation. `nativepoint` ships OFF (default byte-identical)
and stays as the lever that becomes live the day a world section publishes the bit. The tool gained
`--baseline-b <md5>` so an arm that reproduces a known baseline prints `★ LEVER INERT` instead of reading as
"neutral". Detail:
`docs/gbi-free/findings/3ds6-the-filter-family-is-dead-by-population-and-the-lod-ceiling-owns-2-2-percent.md`.

### iter 182 — the SHAPE of the residual, from the standing pair (no boot, no render change, no new row)

Not a device run: the standing pair already on disk was re-scored with a new instrument,
`tools/ppm_scale_split.py` (splits each arm into a 17×17 low band and a `luma − box(r=3)` high band, then names
the relationship: `POSITION` / `RESAMPLING` / `CONTENT`, each of which the tool's `--selftest` reaches on
synthetic input). Arm A `/tmp/iter181/A.ppm` = `d1faf4ce…`, arm B `/tmp/iter181/B.ppm` = `9a9100fa…` — the
standing row above, unmodified; the tool only reads the two files:

```
  raw        mae   5.9480
  COARSE  r=8 mae   2.6444   slope  0.830   r2 0.887   after-affine   2.4752
  FINE    r=3 sd A   6.059 B   4.552  ratio 0.751  corr  0.222   ac-x  0.16/ 0.48   ac-y  0.53/ 0.69
  SHIFT  low-band mae   3.4391 ->   3.4391 at (+0,+0)  removes   0.0 %
VERDICT: CONTENT
```

**Verdict: the residual is two mechanisms and neither is a resampling.** 44 % of the raw `mae` survives a
17×17 low-pass and is an affine pair at gain **0.830** (`r² 0.887`) — a measured coarse contrast deficit, the
first clean estimate of it, because every earlier affine fit was frame-wide and landed at `slope 0.69, r² 0.63`
between the two bands. The other 56 % is fine detail the two arms do not share (**correlation 0.222**, sd ratio
0.751) and no shift explains it (±4 px search returns `(+0,+0)`, removes 0.0 %). So the sampling family's two
predictors both fail — a filter/LOD/uv difference would keep the fine band correlating, a geometry/projection
difference would be a shift — and the value/mix family is confined to the coarse half. Detail:
`docs/gbi-free/findings/3ds6-the-residual-is-two-mechanisms-and-the-fine-one-is-not-a-resampling.md`. The next
unit is named there: a per-draw `[natdraw]`/`[gbdraw]` line (draw ordinal + texture content hash + `cc`) on both
arms, to compare which content each arm BINDS to draw N — the one comparison the two texture censuses (iter
170 contents, iter 171 events) never made. No lever, no default change, and the standing row above is unchanged.

### iter 186 — exhaustive native binding census, two-arm read (`warp 2000`, frame 300)

| when | arm B | frame | mae | bad_pct | md5 A | md5 B |
|---|---|---|---|---|---|---|
| 2026-11-30T09:45Z | `native s1,s2,s3,s4,s5,s7` + exhaustive `natdraw` binding census | 300 | 6.0475 | 27.3875 % | d1faf4ce | 9a9100fa |

Both arms `BOOT_OK`; md5s are the **standing** pair (`d1faf4ce…` / `9a9100fa…`), so the census broadening is
pixel-neutral (debug-only). The native census now enumerates all 32 draws (2 replay passes = 64 rows). Distinct
`thb` on frame 300: reference world window (`[gbdraw] o=2..12`) = 5, native world (`mat=1..27`) = 8, **shared
= 2**, native-only = 6, reference-only = 3; the four native weapon draws are all shared with the reference's
`o=15..18`. Six exact cross-arm hash matches (2 world, 4 weapon) prove the bytes-only identity is comparable,
so the unequal ones are genuinely different bound content, and the two world populations are disjoint (greps
0/0). Not a per-surface verdict yet: ordinals are unstable (iter 185) and `fullyOut=13` native draws are
off-panel. **NEXT:** add a per-draw on-panel flag to `natdraw`, re-diff on-panel only. Detail:
`docs/gbi-free/findings/3ds6-the-native-binding-census-is-exhaustive-and-the-world-binds-a-different-texture-population.md`.

### iter 187 — the binding census partitioned by PANEL COVERAGE (`warp 2000`, frame 300)

| when | arm | frame | mae | bad_pct | md5 A | md5 B |
|---|---|---|---|---|---|---|
| 2026-12-05T00:10Z | A `native 0` (reference set) | 300 | — | — | d1faf4ce | — |
| 2026-12-05T00:20Z | B `native s1,s2,s3,s4,s5,s7` + `natcov` | 300 | 6.0475 | 27.3875 % | d1faf4ce | 9a9100fa |

Both arms `BOOT_OK`, both captures real 240×400 frames (arm A 95 888 / 96 000 non-black, arm B 96 000), and both
md5s are the **standing** pair — so the new `natcov` line (record-time, one row per staged draw, carrying
`pan=`/`band`/`vm`/`str` + NDC bbox + `thb`) is pixel-neutral. `natcov` at `f=300` = 32 rows, `pan=1` 19 /
`pan=0` 13, which matches the aggregate `census … fullyOut=13 inPanel=19` exactly.

**Reference-set completeness was checked this time:** `[gbdraw]` is capped at 24 lines/frame, so the arm-A set is
only a set if the cap did not bite — frame 300 printed 23 rows for 23 recorded cmds (the independent uncapped
`natfogref … of 23 fast3d cmds`).

Open-panel read: the 6 "native-only" hashes of iter 186 split **3 off-panel** (`1f19eed1`, `75d76b98`,
`d0199df5` — exonerated) + **3 on-panel** (`28c215a8`, `446630dd`, `fb38e716` — the divergence), while the
reference's three world-only contents (`4bd95f5e`, `10b9d23f`, `ad1756b0`) never reach an on-panel native draw.
The substitution **preserves order**: the two 5-slot first-appearance sequences align under one bijection
(`4bd95f5e→28c215a8`, `10b9d23f→fb38e716`, `ad1756b0→446630dd`) with the two shared contents in the same slots,
which excludes the binding-order family (lag / stale handle / off-by-one). And the engine's own texture-change
token stream is identical across the arms (753 tokens, diff = 18 trailing events from arm B's later frames), so
the arms walk the same sources — the divergence is in **how that event's texture is produced/bound**, not which
sections were drawn. Detail:
`docs/gbi-free/findings/3ds6-the-on-panel-world-binds-a-three-way-substituted-texture-set.md`.

### Iter 188 — the three substituted pairs, priced (same frame, both arms)

Both arms booted `BOOT_OK` on the identical frame-locked cfg (`warp 2000`, `tick 0`, `fps 0`,
`capture_frame 300`, `debug 1`); captures are the standing pair — A `d1faf4ce184ad37ca05fdeff03834481`,
B `9a9100fa63e0bcd313c47465b5ca1a13`. The instrument (four channel sums on both per-draw lines) moved no pixel,
which is the null this read required.

| arm A content (reference) | dims / n | sums r,g,b,a | arm B content (native) | dims / n | sums r,g,b,a |
|---|---|---|---|---|---|
| `4bd95f5e` | 32x42 / 1344 | 65832, 79851, 50410, 342720 | `28c215a8` | 32x32 / 1024 | 50995, 61605, 39254, 261120 |
| `10b9d23f` | 32x42 / 1344 | 45583, 44912, 39820, 342720 | `fb38e716` | 32x32 / 1024 | 35497, 35001, 31013, 261120 |
| `ad1756b0` | 32x42 / 1344 | 114848, 112225, 92119, 342720 | `446630dd` | 32x32 / 1024 | 88251, 86278, 70936, 261120 |
| `8722d239` (shared) | 64x64 / 4096 | 88772, 135068, 49553, 402900 | `8722d239` | 64x64 / 4096 | 88772, 135068, 49553, 402900 |
| `e5640a42` (shared) | 64x64 / 4096 | 159389, 229010, 116671, 689265 | `e5640a42` | 64x64 / 4096 | 159389, 229010, 116671, 689265 |

Verdict: **texel-count divergence, not palette and not a different image.** Alpha sums are exactly `255*n` on
all six divergent sides (= both fully opaque) and the alpha ratio is exactly `1344/1024 = 1.3125`; RGB sums
ratio 1.284–1.301 with per-texel means agreeing to 0.8–2.2 %. The two shared rows cancel in all four channels
— the control that makes the difference readable. Detail:
`docs/gbi-free/findings/3ds6-the-substituted-pairs-differ-in-decoded-texel-count-not-in-palette.md`.

## iter 189 — instrument boot only (no new B arm; no default changed)

The import-state census (`[gbimp]`, `debug 1`) is a reference-arm instrument, so this iteration booted **arm A
alone** rather than a new A/B pair: `native 0`, `warp 2000`, `tick 0`, `fps 0`, `capture_frame 300`, `debug 1`
→ `VERDICT: BOOT_OK`, capture md5 `d1faf4ce184ad37ca05fdeff03834481` — the standing reference md5, so the
instrument is pixel-neutral and arm A is reproducible across boots. The standing B row
(`9a9100fa63e0bcd313c47465b5ca1a13`, `mae 6.0475`) is unchanged because no default moved.

The `[gbimp]` read names the residual's per-surface mechanism as *reference-owned*: 23 base-level imports at
`32x42` (span 2746 B from the hard-coded `gsDPLoadBlock(..., 1372, ...)` in `mip_map_dl`) against 23 tile-1
imports of the same textures at `32 x 32`. Detail:
`docs/gbi-free/findings/3ds6-the-42-row-height-is-the-engine-mip-pyramid-loaded-as-rows.md`.
Guest cfg restored byte-for-byte (it was never mutated this turn: arm A's key was already `native 0`).

## iter 191 — the mip-height repair collapses the substitution; the metric does not move

Iter 190 changed the reference arm (`PLATFORM_3DS`-gated), so this row is a *new* A, not a new B:
A is now `a1541468` (was `d1faf4ce`), B still `9a9100fa`. `mae 6.0923` vs `6.0475` on the pre-fix A
against the *same* B — the repair did not improve parity. It did remove the texture-content
divergence: the reference's boot census now carries **0** occurrences of the three arm-A-only hashes
(`4bd95f5e`, `10b9d23f`, `ad1756b0`) and `915/610/1220` of the three arm-B hashes (`28c215a8`,
`fb38e716`, `446630dd`) **with iter 188's exact channel sums**, so both arms now upload identical
textures. Pre-fix A vs post-fix A is AC-neutral (`--by-grad` ratio 0.999…1.064) while the residual
against B is a luma-dependent, sign-flipping contrast loss (whole-frame `--by-luma` `+8.44 … −44.19`
through a pivot near luma 65). Post-fix A reproduces `a1541468` on a second boot (A/A). Detail:
`docs/gbi-free/findings/3ds6-iter191-the-mip-height-repair-collapses-the-substitution-and-parity-does-not-move.md`.
Guest cfg restored (the AB tool's trap); the extra A/A boot used the restored `native 0` cfg.
| 2026-11-30 | `s1,s2,s3,s4,s5,s7 + nativefogscale 25` | 300 | 12.1624 | 54.5312 % | a1541468 | b41920a2 |

Iter 193's arm is a **no-code** probe of the fog lever's *range*: the standing arm-B mask plus
`nativefogscale 25` (a 4× reduction of the native fog factor). It is the third arm of a
three-way comparison against the two captures already on disk (A `a1541468`, B `9a9100fa`), so the
`mae 12.16` above is *A vs B′* — B′ is much worse than B's `6.09`, as expected for a lever whose
optimal value is near 100. The number that matters is the region table: **B vs B′ is bit-identical in
the whole near band** (`x<40` of the capture, all rows, `0/16000` pixels, `max|Δ| = 0`) while the same
constant moves **56.8 %** of the frame. The band's fog factor is therefore clamp-pinned, which retires
`nativefogscale` as a band instrument and splits the band's residual into a fog bias (removed by
`nativefog 0`, mean `+6.24 → +1.33`) over a contrast deficit that survives fog-off (local detail
`6.71` vs A's `11.87`). Detail:
`docs/gbi-free/findings/3ds6-the-fog-factor-is-pinned-and-the-residual-has-three-owners.md`.
| 2026-11-30T11:12Z | `native s1,s2,s3,s4,s5,s7 + nativeshade=1` | 300 | 7.5579 | 35.8000 % | a1541468 | 35c7e3f5 |
| 2026-11-30T13:55Z | `native s1,s2,s3,s4,s5,s6,s7` | 300 | 6.9948 | 29.6438 % | a1541468 | c5e9c13e |
| 2026-11-30T13:56Z | `native s1,s2,s3,s4,s5,s7` | 300 | 6.0923 | 27.6052 % | a1541468 | 9a9100fa |

## 3DS-7a — the dynamic transport lands: S6 sky is native, measured against the same A

The first of the six Phase-3DS-7 transports. `tgfx_draw_dyn_mvp` (was a `(void)` stub) now expands a
`TGfxVtxDyn` list into the **same** 10-float VBO layout the retained-mesh path writes, stages the **same**
material plan at the **same** record-time marker, and queues the **same** `NATF_WORLD` cmd — so replay has
one path (`tgfx_c3d_apply_native_draw` + the shared viewport/clip rect + `DrawArrays`) and the sky lands in
DL stream order and per-eye like a world section. `tgfx_native_seam_supported()` now reports S6. Only
`TGFX_PRIM_TRIS` is accepted; the sky stages triangles (`scene.c` expands each sky quad), so that is the
whole shape S6 needs, and a non-TRIS prim is REFUSED rather than drawn as independent triangles.

| date (UTC) | arm B mask | frame | mae | bad_pct | A md5 | B md5 |
|---|---|---|---|---|---|---|
| 2026-11-30T13:55Z | `native s1,s2,s3,s4,s5,s6,s7` | 300 | 6.9948 | 29.6438 % | a1541468 | c5e9c13e |
| 2026-11-30T13:56Z | `native s1,s2,s3,s4,s5,s7` (control, no S6) | 300 | 6.0923 | 27.6052 % | a1541468 | 9a9100fa |

Both arms `BOOT_OK`; the control row reproduces the standing B md5 `9a9100fa` **exactly**, so the pair is
controlled (same A md5 `a1541468`, same cfg, same boot path) and the only moved variable is the S6 seam. The
two B captures differ ⇒ the dynamic transport **executed** (a no-op would have reproduced `9a9100fa`).

Per-band A-vs-B `mae` (40-row bands of the 240x400 capture; sky is the upper/middle band):

| band (rows) | mae, no S6 | mae, S6 | bad% no S6 | bad% S6 |
|---|---|---|---|---|
| 0-40 | 9.20 | 9.22 | 36.7 | 36.9 |
| 40-80 | 6.07 | 7.22 | 18.4 | 22.6 |
| 80-120 | 3.90 | 5.81 | 10.5 | 16.6 |
| 120-160 | 3.66 | 4.19 | 12.8 | 12.8 |
| 160-200 | 3.29 | 3.70 | 11.5 | 11.5 |
| 200-240 | 3.39 | 4.12 | 12.2 | 12.4 |
| 240-280 | 3.97 | 5.61 | 13.3 | 15.2 |
| 280-320 | 8.17 | 10.75 | 21.7 | 28.5 |
| 320-360 | 8.64 | 8.71 | 34.6 | 34.9 |
| 360-400 | 10.63 | 10.61 | 42.9 | 42.4 |

The sky **renders** (top-120 mean luma 61.4 vs the reference's 60.2, 0 % near-black on both arms — not a
missing/black fan), and its own residual is larger than the GBI sky's on this frame (+0.9 whole-frame `mae`,
concentrated in rows 40-320). This box's acceptance is "the transport exists and carries a measured A/B
row" (3DS-6's `mae ≤ 2` is parked and not a prerequisite), so the residual is recorded, not chased here.
Detail: `docs/gbi-free/findings/3ds7a-the-dynamic-transport-is-the-mesh-transport-with-a-float-vertex-source.md`.
Guest cfg restored by the tool after both arms.
| 2026-11-30T14:01Z | `native s1,s2,s3,s4,s5,s7,s8 + warp=6000 + capture_frame=64` | 64 | 16.7766 | 46.1354 % | 68a8343e | 1db11100 |
| 2026-11-30T14:02Z | `native s1,s2,s3,s4,s5,s7 + warp=6000 + capture_frame=64` | 64 | 13.5434 | 40.2271 % | 68a8343e | cd0f233f |
| 2026-11-30T14:04Z | `native s1,s2,s3,s4,s5,s7,s9 + warp=6000 + capture_frame=190` | 190 | 15.3083 | 45.8281 % | 40da9ede | aa6dc0ac |

## 3DS-7b — S8/S9 need no transport: the TRIS dynamic path already is theirs

Both seams stage `TGFX_PRIM_TRIS` (`particle.c:3030`, `fx.c:847`), so enabling them is two capability
cases in `tgfx_native_seam_supported()`; the transport, plan freeze, queue, replay, viewport/scissor,
MIRROR wrap and `tex_q` are the world/sky path's. Rows above: **pflame** (w6000 f64, the PC leg's
S8 seam-ownership scene — the `particles` scene is vacuous, see `s8-particle-oracle-was-vacuous.md`)
with S8 and its control, and **fx6000** (w6000 f190, the S9 ownership scene). Attribution is the
control pair, not A-vs-B: control-B `cd0f233f` → S8-B `1db11100` is `mae 3.4190 / bad 7.26 %`
(max_delta 189) confined to two 20x20-cell blobs, i.e. S8's billboards entered the frame; an inert
lever would have reproduced the control md5 exactly. The S8 residual is much larger than PC's
`mae 1.13 / 0.05` because a particle is a translucent, alpha-blended draw, i.e. the parked 3DS-6
material residual's surface — recorded, not chased (3DS-6's `mae ≤ 2` is not a prerequisite here).
**Still open:** the frame-190 control (mask without `s9`) so S9's own contribution is attributed the
same way, plus a `[tgfx3ds] native dyn QUEUED` population line from a `debug 1` boot.
Detail: `docs/gbi-free/findings/3ds7b-particles-and-fx-ride-the-tris-dynamic-transport.md`.
| 2026-11-30T14:14Z | `native s1,s2,s3,s4,s5,s7,s10 + warp=0 + capture_frame=64` | 64 | 9.0181 | 37.9760 % | c98bb37e | 60375417 |
| 2026-11-30T14:16Z | `native s1,s2,s3,s4,s5,s7,s10 + warp=0 + capture_frame=300` | 300 | 8.8212 | 37.7719 % | d71c198c | 2d9b83ea |

**3DS-7c (S10 HUD/text/menus) — transport rows.** Mask `s1,s2,s3,s4,s5,s7,s10`, `warp=0`, two frames.
Both arms `BOOT_OK`; in arm B's `boot.log` the staged 2-D draws reach the rasterizer
(`[tgfx3ds] native dyn QUEUED nv=6 mat=100..107 cc=35 2d`, i.e. the two-tile glyph combiner
`TGFX_CC_MULTIBIT_ALPHA_PASS2` resolved a plan, with no `NO PLAN` / `QUEUE REJECTED` / `not implemented`
lines), so S10's transport is live — but **these rows are no-regression datapoints, not a parity verdict**:
at `warp 0` frames 64 and 300 *neither* arm has HUD pixels (count of `min(rgb) > 150`: A=1, B=0), so there
is nothing HUD-shaped for the diff to attribute. The S10 parity target is carried to **3DS-7f**, which must
include a frame with the HUD up (and a menu frame) — `mae 8.8` here is the standing 3DS-6 material residual's
range, not a 2-D measurement.

| UTC | arm B | frame | mae | bad_pct | A md5 | B md5 |
|---|---|---|---|---|---|---|
| 2026-11-30T07:13Z | `native s1,s2,s3,s4,s5,s7,s10 + warp=0 + capture_frame=64` | 64 | 9.0181 | 37.9760 % | c98bb37e | 60375417 |
| 2026-11-30T07:14Z | `native s1,s2,s3,s4,s5,s7,s10 + warp=0 + capture_frame=300` | 300 | 8.8212 | 37.7719 % | — | — |

Detail: `docs/gbi-free/findings/3ds7c-the-screen-space-quad-is-a-record-time-fan-and-a-mono-replay.md`.

| 2026-11-30T14:25Z | `native s1,s2,s3,s4,s5,s7,s10,s11 + forcemap=1` | 300 | 6.3301 | 28.5688 % | d9924624 | 5b38237e |
| 2026-11-30T14:26Z | `native s1,s2,s3,s4,s5,s7,s10 + forcemap=1` | 300 | 6.3301 | 28.5688 % | d9924624 | 5b38237e |
| 2026-11-30T14:38Z | `native s1,s2,s3,s4,s5,s7,s10,s11 + forcemap=1 + capture_frame=300 + warp=0 + debug=1` | 300 | 8.8030 | 37.7052 % | 9adaf3f1 | 1d1e8150 |

## 3DS-7d (S11 automap) — an exact transport under a world-shading residual

Row 14:38Z above is this seam. Mask `s1,s2,s3,s4,s5,s7,s10,s11`, `warp=0`, `forcemap=1`,
`capture_frame=300`, both arms `BOOT_OK`, captures differ. Two facts make the row a verdict
rather than a boot:

- **The map is in the scene.** `forcemap` (`tmove.c CTMove__UpdateMap`) holds `MapToggle` — a scene
  lever both arms share, so it cannot bias the diff. Diffing two boots of the SAME native arm
  (`forcemap 1` vs `0`, same frame) gives the map's footprint: **498 px**, bbox `(5,139)-(197,260)`,
  **2.12 % bbox fill** (thin lines, not a panel).
- **S11 is pixel-exact there.** On those 498 px, `mae(A,B) = 0.0`, `max_delta = 0`. Off-footprint
  `mae = 8.849`, so the row's whole-frame `mae 8.8030` is entirely the standing 3DS-6 world-shading
  residual — S11 contributes zero.
- **Both matrix scopes drawn.** `DoDrawMap` stages one LINES batch per scope (`mMap` at `map.c:1007`,
  `mIdent` compass at `:1054`). The device log shows a per-frame pair with different segment counts:
  `native lines QUEUED segs=2` (player marker) + `segs=6` (compass), later `segs=17` (revealed
  region edges) + `segs=6`. No `NO PLAN`, no `QUEUE REJECTED`.

**Retraction of the earlier map rows (14:25Z and 14:26Z):** both reported the same pair of md5s
(`d9924624` / `5b38237e`) for the mask WITH and WITHOUT `s11`. Identical captures across a mask
change mean the seam was inert at the time (S11 was not yet in `tgfx_native_seam_supported()` /
not staged), i.e. those two rows measured the map **absent**, not S11 parity. The observations
stand as recorded; the inference "S11 adds nothing" is retracted and superseded by 14:38Z.

Detail: `docs/gbi-free/findings/3ds7d-the-automap-transport-is-pixel-exact-on-device-and-the-map-footprint-is-the-instrument.md`.
| 2026-11-30T14:46Z | `native s1,s2,s3,s4,s5,s7,s10,s13 + forcetint=255,0,0,255` | 300 | 0.6928 | 1.1510 % | 592b408b | 39de5f69 |

## 3DS-7e (S13 screen tint) — pixel-exact on the tint's own footprint, under the HUD

Row 14:46Z above is this seam (mask `s1,s2,s3,s4,s5,s7,s10,s13`, `warp 2000`, `capture_frame 300`,
`forcetint=255,0,0,255`, both arms `BOOT_OK`). The tint alpha is deliberately **255**: at full
opacity the arms' agreement stops depending on the parked 3DS-6 world-shading residual, so the
row measures the tint's COVERAGE and COLOUR directly instead of averaging them into a shading
diff.

- **The tint's own footprint is exact.** Splitting the frame at the only pixels that are not
  tint-red in either arm (the HUD, bbox `(11,55)-(39,125)` on the rotated 240x400 panel):
  **outside it, 93 941 px, `mae = 0.0000`, `bad_pct = 0.0`** — the entire visible surface is the
  identical `255,0,0`. The row's whole-frame `mae 0.6928 / bad_pct 1.151 %` is *entirely* the
  2 059-px HUD box (`mae 32.3` there), i.e. the standing S10 HUD placement/AA residual carried to
  3DS-7f, not S13.
- **Coverage is the whole panel, not the 4:3 rect.** Every edge row/column pixel is tint-red in
  BOTH arms (3840/3840) — the native quad spans NDC ±1, matching the interpreter's broadening of a
  full-screen `gDPScisFillRectangle` to the full widescreen output (the `gfx_pc.cpp`
  `gfx_dp_fill_rectangle` rule), so no letterbox/pillarbox band leaks the world through.
- **Stream position proved, not assumed (the iter-127 trap).** The tint must replay at its DL
  marker — after the world it fades, *under* the HUD — and the device log shows exactly that
  ordering: the staged draw is `[tgfx3ds] native dyn QUEUED nv=6 mat=76 cc=25 2d` (a 6-vertex 2-D
  `TGFX_CC_PRIMITIVE` = the fanned screen quad) emitted once per frame immediately BEFORE the HUD
  glyph batches (`cc=35`), and the replay list that follows is
  `[c3d] replay native idx=2 cmd=3 verts=6 flags=00000004` — `flags 0x4` = `NATF_2D`, the mono 2-D
  transform — ordered between the world draws (`idx=1 verts=24 …`) and the HUD (`idx=3 verts=48`).
  Had the tint been appended at end-of-frame the HUD box would differ by the tint blend, not by a
  glyph-placement residual.
- **Caveat on attribution (stated so the next reader is not misled):** pixel equality alone cannot
  attribute S13, because the seam's fallback is the GBI fill and, measured here, the two arms are
  identical on the tint's surface. The attribution in this row is the POPULATION log above (the
  staged native 2-D PRIMITIVE cmd), exactly the discipline 3DS-7c/7d used.

Detail: `docs/gbi-free/findings/3ds7e-the-tint-is-exact-on-its-own-footprint-and-under-the-hud.md`.
| 2026-11-30T14:53Z | `native all` | 300 | 6.9673 | 29.4823 % | a1541468 | dfbbc1fb |

## 3DS-7f (`native all`) — every transport present; the row is the standing 3DS-6 residual

Row 14:53Z above is the capability-gate sweep: `native 0` vs `native all`, guest arm `warp 2000`,
`capture_frame 300`, both arms `BOOT_OK`, captures differ (A `a1541468` / B `dfbbc1fb`).
`mae 6.9673`, `bad_pct 29.4823 %`, `max_delta 193`.

What makes it a verdict rather than a boot is the same-day control family, all sharing arm-A md5
`a1541468` (so the reference frame is identical across the three):

| arm B mask | mae | bad_pct | row |
|---|---|---|---|
| `s1,s2,s3,s4,s5,s7` (world only) | 6.0923 | 27.6052 % | 13:56Z |
| `s1,s2,s3,s4,s5,s6,s7` (+ sky) | 6.9948 | 29.6438 % | 13:55Z |
| `all` (this row) | 6.9673 | 29.4823 % | 14:53Z |

`all` lands **on** the sky row, not above it: the seams the gate newly answers — S10 (HUD), S11,
S12 (sun), S13, S14 — add no measurable residual of their own here. The whole delta over world-only
is the parked 3DS-6 world-shading residual that the sky and HUD surface. That is 3DS-7f's bar (every
transport exists, each carries a measured row), **not** 3DS-6's `mae ≤ 2` bar, which stays parked.

Caveat on the newly-enabled bits, stated so the row is not over-read: **S4** cannot execute its
clear (the applicator is gated on `tgfx_frame_owned()`, 0 while Fast3D owns clear+present) and
**S14** is consulted by no code — both are truthful capability answers, not new pixels. **S12** is
the only one that changes behaviour (it swaps the z-readback for the CPU region-graph ray), and at
this scene the sun is not visible, so its contribution here is 0 by construction; its PC-leg row
(`AB-REPORT.md`: `sun` `mae 0.32` at `mask=all`) is the parity evidence.

Still open under the box: a whole-frame row **per scene**. This row covers `w2000`; `w0`, `w0-nohud`,
`w6000`, `w8000`, `title`, `pause`, `map`, `sun` and `tint` each remain one `--mask all --set …`
run.

Detail: `docs/gbi-free/findings/3ds7f-the-last-three-capability-bits-need-no-new-transport.md`.
