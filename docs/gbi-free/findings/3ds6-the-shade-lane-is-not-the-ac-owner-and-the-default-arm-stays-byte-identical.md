---
title: "3DS-6 — the shade lane is not the AC deficit's owner, and the new branch's OFF arm is byte-identical"
type: finding
status: accepted
created: 2026-11-30
updated: 2026-11-30
source: session
iteration: 152
confidence: high
project: turok
tags: [gbi-free, 3ds, citro3d, ablation, shade, vertex-shader, 3ds-6, byte-identical]
---

# 3DS-6 — the shade lane is not the AC owner; the new ablation branch costs zero pixels when off

**Box state: 3DS-6 still OPEN.** This iteration executed the probe iter 151 named (§7): make the shade lane
ablatable, then read whether the near band's `sdB/sdA` moves toward 1.0. It does not move toward 1.0 — it
**crosses** it (0.85 → 1.18) while `mae` gets worse at every scope. The shade is therefore *delivered, live and
closer to the reference than any constant*, which retires it as the frame residual's owner and points the next
probe strictly downstream of it.

---

## 1. The lever, as built

| piece | file:line |
|---|---|
| uniform declaration + the ablation block in the vertex shader | `port/fast3d/shaders/tgfx_native.v.pica:72`, `:206-209` |
| uniform resolve + its entry in the readiness gate | `port/src/tgfx_c3d.c:184`, `:200` |
| the write (the only place the program's uniforms are set) | `port/src/tgfx_c3d.c:2282-2283` |
| `turok.cfg` key: declare / parse / save | `port/src/config.c:170`, `:476`, `:555` |

The shader block is two instructions, and the reason it is written this way is the PICA operand rule the file's
header already documents (a constant/uniform is only encodable in the **source1** slot):

```
	ifu shade_white
		mul r4.xyz, zerovec, r4
		add r4.xyz, onevec, r4
	.end
```

It runs *after* both arms of the shade computation have landed in `r4.rgb` (the lit arm's `min r4, c255, r4;
mul r4.xyz, inv255, r4` and the unlit arm's `mul r4, inv255, incn`), and it deliberately leaves `r4.w` alone —
`r4.w` is where the fog factor rides (`tgfx_native.v.pica:231-233`), so zeroing the whole vector would have
ablated the fog stage too and made the result uninterpretable.

The uniform is read at upload time rather than threaded through `c3d_native_upload`'s signature
(`port/src/tgfx_c3d.c:2282`), because that function is the *only* writer of the native program's uniforms — the
world path and the `nativedrawprobe` path cannot disagree about the knob.

Device confirmation that the uniform actually resolved (boot.log, `debug 1`):

```
[tgfx3ds] native vshader: shbin=880B loc mvp=0 uvx=4 tgv=8 lights=10 fogv=19
          bools uv_quant=0x68 texgen=0x69 light=0x6a fog=0x6b shadew=0x6c
```

Five bool registers, `0x68..0x6c`, all inside `C3D_BOOL_LOC_OK`'s window.

## 2. The OFF arm is byte-identical — measured, not asserted

`nativeshade 0` on the rebuilt ROM, same `warp 2000` / `capture_frame 300` / native mask, compared against the
**pre-change** baseline capture of the same frame:

```
tools/ppm_ab.py /tmp/iter151_B.ppm /tmp/iter152_shade0.ppm
  mae 0.0000   bad_pct 0.0000 %   max_delta 0   identical yes
```

Two facts at once, and both were worth the boot: an `ifu` branch whose uniform is false costs **exactly zero
pixels**, and the frame-locked capture reproduces bit-for-bit **across a rebuild** (not only across a knob).

## 3. The ON arm, frame scope

| arm | `mae` | `bad_pct` | `max_delta` |
|---|---|---|---|
| baseline (shipped shade) | **6.0475** | **27.3927 %** | 98 |
| `nativeshade 1` | 7.5614 | 36.3281 % | 172 |

Frame `mae` +25 %, `bad_pct` +9 points, worst pixel nearly doubles. For comparison the `nativemip 1` lever moved
the frame the other way (`6.0475 → 5.9146`, iter 151 §3) — so this is not "any lever makes it worse"; the
ablation is aimed at a term that is currently *helping*.

## 4. The near band — the sd ratio crosses 1.0 instead of approaching it

The band rect is the same half-open capture region iter 151 §4 used, `(0, 280, 44, 320)`:

| arm | B mean RGB | sd A/B | eq % | `mae` |
|---|---|---|---|---|
| baseline | 101.2 / 70.4 / 35.6 | 33.6 / **28.5** (0.85) | 2.3 | 21.66 |
| `nativeshade 1` | 117.0 / 83.5 / 48.8 | 33.6 / **39.5** (1.18) | 0.1 | 31.56 |

This is the number the hypothesis was falsifiable against, and it fails in an informative direction. The
`natshade` census says the lit draws' mean shade is 0.705 (`boot.log`: `natshade f=300 lit=4 of 32 … shade=0.705
amb=0.242 dir=0.530`). If the shade were *flat or near-flat* — a lane that washed the texel toward a constant —
then replacing it with 1.0 would raise the **mean** by roughly 1/0.705 and leave the **sd** close to its
baseline. Measured: the mean rose ×1.156 while the sd rose ×1.386. The shade is therefore *not* a contrast
sink; it varies and it varies in a direction that already resembles the reference's. Both candidate readings of
"the shade owns the deficit" are dead:

* "the shade is too flat" ⇒ the sd would not have jumped;
* "the shade is missing" ⇒ the OFF arm would have been *closer* to the reference, not further.

## 5. Per draw — and one row that proves it cannot be the shade at all

`tools/ppm_ab.py … --owner ownermap.pgm --owner-log boot.log`, baseline → `nativeshade 1` (cc/flags are the
baseline row's, unchanged by the lever):

| mat | probes | `mae` | `sdB/sdA` | signed | cc | verdict |
|---|---|---|---|---|---|---|
| 29 | 15 | 25.59 → 35.78 | 0.93 → 1.32 | −0.84 → +14.78 | 13 | shade load-bearing; 1.0 is too bright |
| 31 | 6 | 15.48 → 23.09 | 1.16 → 1.43 | +12.88 → +21.47 | 13 | ditto |
| **30** | 1 | **20.99 → 20.07** | **0.49 → 0.48** | **−19.80 → −18.06** | 13 | **invariant ⇒ this combiner never reads the shade** |
| 6 | 97 | 6.33 → 11.50 | 0.62 → 0.91 | +0.79 → +8.97 | 12 | band owner; shade helps a lot |
| 10 | 98 | 10.53 → 10.65 | 0.65 → 0.65 | +1.17 → +1.28 | 12 | band owner; **invariant** |
| 8 | 128 | 6.66 → 7.41 | 0.85 → 0.89 | −0.56 → +1.15 | 12 | band owner; slightly worse |
| 2 | 32 | 7.01 → 7.21 | 0.94 → 0.96 | −1.79 → +0.22 | 12 | band owner; slightly worse |
| 22 | 54 | 5.48 → 5.54 | 0.75 → 0.75 | +0.52 → +0.59 | 12 | band owner; invariant |

Two classes of row, both negative for the hypothesis:

* **Load-bearing rows** (`mat 29/31/6`): forcing the shade to 1.0 makes them much worse. These draws are *using*
  the shade and their computed value is nearer the reference than white — the shade lane is not their deficit.
* **Invariant rows** (`mat 30`, `mat 10`): the ablation does not reach them, so their residual provably lies
  **downstream of the shade lane** — for `mat 30` that is a `cc=13` draw with the second-worst per-pixel `mae` in
  the frame. A single-probe row is weak evidence about *magnitude*, but it is decisive about *reach*: the lever
  that changes every other lit row by 5-15 luma moves this one by 1.7.

By probe count the band is owned by the `cc=12 mip=1` world class (`mat 8/10/6/22` = 128+98+97+54 = 377 of the
400 lattice probes); by per-pixel worst it is owned by the `cc=13` weapon draws (`mat 29/30/31`). §5 says the
shade is retired for **both** classes, which is the cross-class result iter 151 §7 asked for.

## 6. Disposition

* **Retired:** the computed-shade lane as the frame's or the band's AC deficit owner (`mat 29/31/6` worse under
  ablation, `mat 10/30` unreachable by it); "the shade is flat / missing" as a mechanism.
* **Confirmed cheaply and kept:** `nativeshade 0` is byte-identical to the pre-change build, and the frame-locked
  capture is reproducible across a rebuild (`identical yes`, `max_delta 0`).
* **Live:** the residual is downstream of the shade lane for at least `mat 10` and `mat 30`. The finding's own
  fallback now applies: the next probe is **`nativestagepass`** (`port/src/config.c:161`, the iter 143 lever)
  walked over the covering stages of the band's owners, read the same way (`mae` + `bad_pct`, per-draw table).
  A stage whose neutralisation moves those rows *toward* the reference is the owner; a stage that moves them
  away is load-bearing and innocent.
* **Named but not done (instrument, not attribution):** iter 151 §6's `ownmat` texture column prints the same
  `tex=%d` (`port/src/tgfx_c3d.c:3412`, reading `mat.tex1` at `:3415`) for 27 distinct materials. Print `tex0`/`tex1` separately
  before that column is used in an argument.

## 7. Lesson

An ablation is only a probe if you read it in **both** directions. This lever could have been written off as a
failure ("forcing white made it worse, so the shade is fine") — the informative part is *how* it got worse: the
mean scaled ×1.156 and the sd ×1.386, i.e. the ablated arm overshoots the reference's contrast, so the reference
lies between the computed shade and no shade, closer to the computed one. And keep a **reach** check in the
table: a row the lever cannot touch (`mat 30`, 1 probe, 1.7 luma of movement) is worth more than its probe count
suggests, because it partitions the frame into "residuals the shade lane can explain" and "residuals it
provably cannot" — and the biggest single residual in the frame is in the second group.

**Corollary.** Add the neutral arm to the same boot you were going to spend: a lever whose OFF value is
byte-identical (`max_delta 0` against the pre-change capture) proves two separate things — no regression from
the new code, and determinism of the instrument across a rebuild — for the price of one capture you already had.

## 8. Patterns and prior art this iteration rests on

* **PICA operand order (constant/uniform only in the `source1` slot)** —
  `10-projects/turok/findings/3ds1-native-pica-vertex-shader.md`. The ablation block is written
  `mul r4.xyz, zerovec, r4` / `add r4.xyz, onevec, r4` for exactly this reason; the "natural"
  `mov r4.xyz, onevec` shape is the one picasso rejects.
* **libctru uniform resolution can return `-1` for the extra fvec uniforms** —
  `50-tooling/citro3d/pica200-libctru-fvec-uniform-register-hardcode.md`. Not biting here, and the
  boot line is the evidence: `loc mvp=0 uvx=4 tgv=8 lights=10 fogv=19 … shadew=0x6c`, so the new bool is
  a real register, not a silently-`-1` no-op (a `-1` fails `C3D_BOOL_LOC_OK` and disables the native path,
  `port/src/tgfx_c3d.c:200`).
* **Per-vertex lighting belongs in the PICA vshader rather than a CPU loop** —
  `30-architecture/patterns/pica200-vshader-hybrid-vertex-lighting.md`. This iteration is the *measurement*
  that the port's vshader lighting is live and load-bearing: ablating it moves every lit row by 5-15 luma, so
  the pattern's premise (the vshader has the lighting and it matters) holds on this engine, and the residual
  is somewhere else.
