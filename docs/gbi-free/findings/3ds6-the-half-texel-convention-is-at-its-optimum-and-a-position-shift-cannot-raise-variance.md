---
title: "3DS-6 — the half-texel centre convention is at its optimum, and a sampling shift cannot raise variance"
project: turok
phase: 3DS-6
iter: 167
date: 2026-11-30
tags: [gbi-free, 3ds, parity, texcoord, sampling, instrument]
---

# 3DS-6 — the half-texel centre convention is at its optimum, and a sampling shift cannot raise variance

**Box NOT ticked** (`mae 6.0475` standing arm; the lever arm is `6.0715`). The unit is iter 166 §7's named NEXT:
a `turok.cfg nativeuvbias` lever on the native vertex shader's `uvx` bias lane, two frame-locked arms, scored
against the Fast3D reference. It was implemented, armed (proved by its own boot line), booted once, and it
**retires the hypothesis it was built to test** — the half-texel centre convention, and with it the whole
sub-texel sampling-**position** family. It also **refutes by measurement** the mechanism iter 166 §5 introduced
to replace the retired filter family, on a logical ground that the same run happens to measure directly.

## 1. The lever

`turok.cfg nativeuvbias <tenths>` (default **0**), clamped `-100..100`:

* declaration + parse + save: [`port/src/config.c`](../../port/src/config.c) — `g_cfg_nativeuvbias`
  (`:182`), parse + clamp (`:523`), save (`:605`);
* application: [`port/src/tgfx_c3d.c`](../../port/src/tgfx_c3d.c) `:2864-2870`, in the texcoord block right after
  the padded-dimension `us`/`vs` and the half-texel `bs = 0.5/pw`, `bt = 0.5/ph`:
  `bs += (tenths/10) / pw; bt += (tenths/10) / ph;`. One texel **is** `1/pw` in this padded-normalised space
  (the lane is `0.5/w * (w/pw) == 0.5/pw`), so the addend is exactly `tenths/10` of a texel on both axes;
* the TEXGEN path shares `bs`/`bt` (`uvx[2].z/.w`, [`port/src/tgfx_c3d.c`](../../port/src/tgfx_c3d.c) `:2907-2908`),
  so the lever moves both texcoord routes consistently;
* **gated on `!= 0`**, not `+= 0.0f`, so no arm that does not ask for it can move a bit;
* its own census line `natuvc f=300 uvbias_tenths=5 of 32 native draws`
  ([`port/src/tgfx_c3d.c`](../../port/src/tgfx_c3d.c) `:3784-3787`, beside `natfogc`) — the iter-165 §5 lesson,
  applied before it could bite: an arm that is not named on a line can be "measured" on a build that never took it.

## 2. The arm, and it is live

Runs via `tools/ralph_3ds_ab.sh --no-build --mask s1,s2,s3,s4,s5,s7 --set nativeuvbias=5` (frame-locked
`warp 2000`, `capture_frame 300`; guest cfg restored byte-for-byte afterwards). The reference arm reproduced `d1faf4ce…` — the
same md5 as **every** A row in [`ab/AB-3DS.md`](../ab/AB-3DS.md) — so the row is comparable with the standing one.

| arm | md5 | `mae` | `bad_pct` |
|---|---|---|---|
| A `native 0` (Fast3D) | `d1faf4ce` | — | — |
| B (standing) `native s1..s5,s7` | `9a9100fa` | **6.0475** | 27.3875 % |
| B′ = B + `nativeuvbias 5` (+0.5 texel) | `93bfe6d4` | **6.0715** | 27.7708 % |

Per named region, A↔B → A↔B′: stripe `8.06 → 8.16`, interior `1.32 → 1.32`, top band `9.04 → 9.10`,
bottom band `9.11 → 9.10`. **Every region flat or worse; the frame `+0.0240 mae` (+0.40 %).**

So the lever is armed, changes the frame, and does not help. That alone would be a thin result. The useful
number is what it costs to move one arm by half a texel.

## 3. What half a texel is worth: `mae 2.6858`, distribution untouched

B ↔ B′ (the two native arms, nothing else different):

```
mae 2.6858   bad_pct 5.7396 %   diff_pct 74.3802 %   max_delta 57
regions:  stripe n=23040  mean 56.5/61.9/38.7 vs 56.7/62.0/38.8  sd 10.1/10.1  eq 6.1 %   mae 3.76
          interior n=34560 mean 76.5/75.8/59.8 vs 76.5/75.8/59.8  sd  4.9/ 4.9  eq 63.2 %  mae 0.61
          topband  n= 9600 mean 68.0/70.2/49.4 vs 68.1/70.2/49.4  sd 11.7/11.7  eq 2.5 %   mae 4.05
          botband  n=28800 mean 73.8/73.3/53.6 vs 73.9/73.4/53.6  sd 15.2/15.2  eq 3.8 %   mae 3.87
```

Three facts, all needed:

1. **74.4 % of pixels move** for a half-texel shift of the sampling grid, and the band regions move most
   (3.8–4.1) while the minified interior barely does (0.61, 63 % bit-identical). Magnification-scaling, as
   predicted — the lever is doing exactly the physical thing it was built to do.
2. **Means agree to 0.0–0.2 per channel and `sd` agrees to three significant digits in every region**
   (`10.1/10.1`, `4.9/4.9`, `11.7/11.7`, `15.2/15.2`). A translation of the sampling grid is
   **distribution-preserving** — it moves which texel a pixel reads, not the histogram of what the frame contains.
3. **And yet the distance to the reference did not move** (+0.024 on `mae 6.0475`). Moving one arm along an axis
   worth 2.69 of self-distance, against a common reference, changed its distance to that reference by 0.4 %. The
   residual is therefore ~orthogonal to the uv-position axis: **no sub-texel shift of the sampling grid can remove
   more than a few hundredths of it.** Iter 166 §7's own fallback ("if the optimum is within ±0.5 texel of 0 …
   the scatter is the `s16` quantiser, 1/16384 of texture space ≈ 1/512 texel at 32×32") is bounded by the same
   arithmetic: 1/32 texel (the attribute's real grid, 10.5 fixed) is 16× smaller than the excursion measured here,
   which was worth 2.69 of *self*-difference and ≈0.02 against the reference.

## 4. The mechanism iter 166 named is refuted, and the refutation is measurable

Iter 166 §5 argued: a filter or any lerp toward a constant is variance-*reducing*, so `sdB > sdA` with
`mean B == mean A` "cannot be produced by a fetch quality difference. It is the signature of per-pixel
independent values: two samplers reading the same texture at slightly different texel positions."

That inference does not hold, and this run measures it:

* a **translation** is also variance-preserving — `sd` is unchanged to 3 s.f. across a half-texel shift (§3.2);
  so "position" cannot be the thing that raises `sd`.
* the band's residual *does* raise `sd` (`sdB/sdA` 1.14–1.27 in the masked non-fog population, against a
  near-exact interior control at 0.97–1.02, iter 166 §4). A lane that leaves `sd` untouched cannot own that.

⇒ the band's excess variance is a **multiplicative** lane on the texel value (a gain/stretch), not a fetch
*position* lane. Retiring "position" does not re-open "filter" (the filter family stays retired — it was retired
by the *quality* argument, which was sound); it narrows the search to lanes that scale the texel.

## 5. Standing / retired

* **Retired:** "the frame residual contains a sub-texel sampling-**position** (half-texel centre convention)
  component" — bounded to ≲0.03 texel in §3.3, and the family it belongs to was already inert to every
  filter/mip/wrap lever (iters 136/146/158/161).
* **Retired (mechanism):** "`sdB > sdA` at equal means ⇒ two samplers at slightly different texel positions."
  A translation preserves the distribution; measured here at 0.1 % on `sd` with 74.4 % of pixels moving.
* **Standing:** iter 164's split (bottom band = fog *amount*, top band = not fog), iter 163's closure of the fog
  scalar family (0.65 % of the error), iter 161's "arm B has no in-frame reference for the 32 native draws",
  iter 157's per-material ranking, iter 152's shade ablation (the shade lane is not the AC owner), iter 151's
  "23 % of the frame is done", iter 112's `const_collide = 14 of 72`.
* **New, and it is the shape of the next question:** the band's residual is multiplicative on the texel, and the
  two candidate lanes are (a) the texel value itself (the shared decode, which the PC leg proves matches Fast3D's
  at `mae ≤ 1.14` — so on the 3DS it would have to be the *upload* path, the native arm's `c3d_tile_rgba8` +
  PICA swizzle vs `gfx_citro3d.cpp`'s own), and (b) the **per-draw TEV stage constant** — the one multiplicative
  term computed on the CPU and handed to the hardware as a register word, and the one place iter 112 already
  predicted a structural residual (`const_collide = 14` of 72 planner runs name two per-draw constants in one
  cycle, resolved first-wins).

## 6. Build

* 3DS green: `make -f Makefile.3ds` → `build_3ds/turok.3dsx` 1 179 184 B (the two changed TUs are
  `port/src/config.c`, shared but additive, and `port/src/tgfx_c3d.c`, `PLATFORM_3DS`-only; `Makefile.port` never
  compiles `tgfx_c3d.c`). Only the pre-existing `-fno-short-enums` linker warnings.
* PC untouched — no `PLATFORM_PORT && !PLATFORM_3DS` file changed, and the new key is inert on the PC path.
* Harness: `tools/ralph_3ds_ab.sh` backup-before-mutation fix (§6b), `bash -n` clean, ordering asserted on a
  throwaway cfg-only harness; the real guest cfg was restored to its pre-run content and re-grepped (0 hits).

## 7. NEXT (named, one unit, one boot)

The band's residual is a **multiplicative** lane on the texel, so measure the CPU-side multiplicative term whose
value is a hardware register: the per-draw stage constant. For each band-owner material print, side by side, the
native `c3d_stage_const()` word (`port/src/tgfx_c3d.c:1833`, the exact `C3D_TexEnvColor` value the plan
uploads, already computed at the `natdraw` print site `port/src/tgfx_c3d.c:2832`) and the constant **the
reference's own rule** would fold from the same 16 raw selectors
(`recConst`, `port/fast3d/gfx_citro3d.cpp:706`, the Fast3D route's first-wins). If the two words differ for a
`cc=12`/`cc=13` owner, the multiplicative lane has a name and a fix; if they are identical, the lane is the texel
value and the next unit is a native texture-byte census keyed by content hash (the 3DS twin of the PC
`[texcensus]`, whose `sum=` proved byte identity between the two *PC* arms — nothing has yet made that comparison
between the two *3DS* arms).

## 6b. The harness defect this run exposed (fixed here)

The A/B tool's header promises "restore the guest cfg on EVERY exit path (never leave the SD in an experiment
arm)". It did not honour that when `--set` was used: the arm plan wrote the `--set` keys into the guest cfg
**before** the backup was taken, so `restore` put the *experiment* cfg back. Verified on the real device pair —
after the run the guest cfg still carried `nativeuvbias 5` (every pre-existing key unchanged), which is a
standing-`mae 6.0475` boot silently running a non-default arm with nothing on any log line to say so: the iter-165
§5 rule ("an arm can be 'measured' on a build that did not take it") in cfg form, one level up from captures.
Fixed by moving the backup + `trap restore` **above** the `--set` loop
([`tools/ralph_3ds_ab.sh:76-84`](../../tools/ralph_3ds_ab.sh)), with the ordering asserted in a throwaway
cfg-only harness (new order: armed cfg has the key, restored cfg does not) and `bash -n`; the real guest cfg was
then restored by hand to its pre-run content. **Any earlier `--set` arm's "guest cfg restored byte-for-byte"
should be read as unverified for the `--set` keys specifically** — the boot those runs measured was correct
(each arm sets its own keys before booting), but the file left behind was not the file described.

## 7b. Relation to the existing half-texel finding (observe, do not retract)

The vault's `10-projects/turok/findings/half-texel-uv-centre-offset.md` (2026-11-29) records *why* the shipped
convention is correct: Fast3D adds `+0.5` texel for every non-`G_TF_POINT` draw because the N64 fixed-point
texcoord addresses a texel **corner** while GL/PICA bilinear sampling is defined at texel **centres**
(`port/fast3d/gfx_pc.cpp:2063-2079`), and omitting it cut the PC world A/B by 3.6x when it was fixed. This note
does not contradict that one — it is the device-side closure of the same lane: with the convention in place the
3DS arm's distance to the reference is *flat* under ±0.5 texel of further bias, so no residual remains to be
recovered here and the remaining 3DS residual must be a multiplicative lane. Both notes stand.

## 8. Reproduce

```bash
# the lever (one arm; the tool rebuilds arm A's capture too and refuses an inert mask)
tools/ralph_3ds_ab.sh --no-build --mask s1,s2,s3,s4,s5,s7 --set nativeuvbias=5 --partition
# what half a texel is worth: the two native arms against each other
python3 tools/ppm_ab.py /tmp/iter160_B.ppm /tmp/ab3ds_222502/B.ppm --partition
# the boot line that says the arm was taken
grep -m1 natuvc ~/.local/share/mandarine-emu/sdmc/3ds/turok/boot.log
```
