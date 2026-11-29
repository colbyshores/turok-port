---
title: "S10 — the sampler lever is LIVE (iter 82's 'inert' was wrong), nearest reproduces the reference's 2:1 pair structure exactly, and only the BLUE channel is wrong"
project: turok
branch: experimental/gbi-free
seam: S10
date: 2026-12-01
status: finding
tags: [gbi-free, s10, hud, ab-parity, instrument-defect, retraction]
---

# S10 — the sampler is live; the residual is one channel, not the filter

Iteration 83. Net-zero source delta (comment correction only). Three measurements, one retraction, and
one sharpened lead that the queued probe (iter 82's "dump the precombined texels") can now attack from
a much narrower assumption.

## 0. Harness provenance first — the captures are deterministic, so the numbers below are comparable

Before any parity claim, the same scene was captured twice per arm and md5'd:

```
ref   (no TUROK_NATIVE)  758a7553c26cd4f58c0d7e1e37952076   (x2, identical)
b1    TUROK_NATIVE=all   d5249b7c471ab835b853ddb2efc59e4c   (x2, identical)
```

`pause` scene, `TUROK_WARP=0 TUROK_FAKEINPUT=9`, `TUROK_CAPTURE_FRAME=90`, `TUROK_MAX_FRAMES=150`,
`TUROK_FPS=0 TUROK_TICK_FPS=0`, 640x480 EGL (`/tmp/turok_ralph/turok`). So run-to-run variance is zero
and an arm-to-arm difference is real code behaviour.

★ Also measured: **the stored golden does not reproduce.** `docs/gbi-free/golden/pause.png` (written
2026-11-28 13:37) vs a *fresh* reference capture is `mae 3.72 / bad_pct 13.97 %`, while two fresh
reference captures are byte-identical. The golden set therefore predates ~10 iterations of committed
Fast3D-side changes (the binary that produced it, `/tmp/turok_golden_build/turok`, is from 11-28 23:35).
This does **not** invalidate the gate — `tools/golden_ab.sh` re-captures its reference every run — but
the stored goldens can no longer be used as an oracle, and the known missing `golden/fx6000.png` should
be regenerated in the same pass whenever the set is next rebuilt.

## 1. RETRACTION — the sampler lever is not inert (iter 82 §2 was a bad arm)

iter 82 reported "nearest and bilinear give identical gate (`mae 2.50 / bad_pct 5.1338`)" and concluded
the sampler filter could not be the residual. Re-measured on the current binary, the two arms differ
over **6.20 % of the frame**:

| arm | mae | bad_pct (>10/255) |
|---|---|---|
| bilinear (`TUROK_NATIVE_HUDPOINT` unset) | 2.50 | 7.8190 % |
| nearest (`TUROK_NATIVE_HUDPOINT=1`) | 2.47 | 7.6520 % |
| bilinear vs nearest | 1.11 | 6.2044 % |

The lever reaches the GL sampler (`port/src/tgfx_gl.c:1385-1395` sets MIN+MAG to `GL_NEAREST`), and
the flag rides `TGfxMaterialKey.flags` through `tgfx_native_stage_dyn`'s `mat = *mat`
(`port/src/tgfx_common.c:760`). Two identical numbers to 5 decimals was the tell; the arm had collapsed.
(iter 82's `5.1338` does not reproduce against *either* a fresh reference or the stored golden — the
same stale-`/tmp` material that its own §3 retracted.)

## 2. The reference IS point-filtered here, and nearest reproduces its structure exactly

`COnScreen__Init16BitDraw` emits `gDPSetTextureFilter(G_TF_POINT)` for these blocks
(`src/PR/tengine/onscrn.c:3229`), and Fast3D honours it per draw (`linear_filter = (rdp.other_mode_h &
(3<<G_MDSFT_TEXTFILT)) != G_TF_POINT`, `port/fast3d/gfx_pc.cpp:2033-2039`; applied as `GL_NEAREST`,
`port/fast3d/gfx_opengl.cpp:774-789`). At the 2x HUD magnification that is **flat in pairs** — one source
texel covers two output pixels. Capture row y=420, x=36..41, 8-bit:

```
ref    (41,41,49) (41,41,49) | (49,49,57) (49,49,57) | (57,57,65) (57,57,65)
b28 nearest (41,41,156)(41,41,156)|(49,49,24) (49,49,24) |(57,57,165)(57,57,165)
b18 bilinear(35,37,96) (43,43,130)|(48,48,81) (53,53,76) |(57,57,113)(59,59,136)
```

★ Two things fall out:

1. **The nearest arm's pair structure is EXACTLY the reference's**, and **R and G match the reference to
   the LSB in all six pixels** (41/41, 49/49, 57/57 — and note 41/49/57 are exact 5-bit expansions,
   i.e. `r5 == g5 == 5,6,7`). The texel *index*, the rect, the UV span and the X/Y mapping are
   therefore all correct. Bilinear destroys the pairs, which is the visible half of the residual.
2. **Only BLUE is wrong**, by ~90 and non-monotonically (156 / 24 / 165 against 49 / 57 / 65), while the
   reference's blue steps by exactly one 5-bit step (8) per texel. So the precombined texture's blue
   channel is noise where R and G are a clean gradient.

## 3. Which narrows the lead, because the decode is not the bug

The precombine (`src/PR/tengine/onscrn.c:3097-3105`) and Fast3D's own RGBA16 importer are the *same
arithmetic*:

```
ours      : r5 = hi>>3 ; g5 = ((hi&7)<<2)|(lo>>6) ; b5 = (lo>>2)&0x1f
gfx_pc    : col16=(hi<<8)|lo ; r = col16>>11 ; g = (col16>>6)&0x1f ; b = (col16>>1)&0x1f
```

(`port/fast3d/gfx_pc.cpp:984-992`; both then expand 5->8 with `(x<<3)|(x>>2)` == `SCALE_5_8`.) With the
texel index proven correct by §2, an identical decode cannot produce a different blue from the same
bytes. What remains is therefore **not** the RGBA16 unpack, and not the sampler; it is one of:

- the **alpha** path (B is the channel most sensitive to a blend mismatch against a blue-ish
  background; the precombine folds ENV.a into texel alpha as `n4*17*opacity/255`), or
- the **low byte of the uploaded texel** (`img[k*2+1]`, whose bits 5..1 are the *only* input to blue,
  while its bits 7..6 also feed G — so a byte-level mixup would have to leave G's top 2 bits intact,
  which is only possible if adjacent texels share them).

★ Note also what the reference's own numbers say: `ref` at (57,57,65) is fully *un*-blended blue if the
background is also ~65... it is the *native* arms that disagree with each other (113 vs 165 for the same
texel), i.e. our texture's blue varies sharply between neighbouring texels — the signature of a
per-texel byte error, not a uniform gain.

**Next probe (narrowed):** dump `s_on16_pix[0..31]` for one staged block next to a hand decode of that
block's first 16 source bytes, both from `COnScreen__Draw16BitGraphic`'s `image` pointer (add the print
inside `on16_tex`, not in the draw path, so it lands once per distinct block). If the bytes agree, the
residual is alpha/blend; if they do not, the write into `s_on16_pix` is the seam.

## 4. Keep decision: `s_on16_tex_point` stays 0

nearest is better frame-wide (2.47 vs 2.50) and **materially** better on the structure §2 exposes, but
it measured *worse* on the staged-block band (crop `640x200+0+240`: 407.88 nearest vs 403.87 bilinear),
which agrees in direction with iter 81's block-band measurement. Two contrary local measurements on a
lever whose whole effect is 0.03 mae frame-wide is not a basis to flip a default, so the flag stays off
and the lever stays env-driven (`TUROK_NATIVE_HUDPOINT`). What *did* change is the declaration comment
(`onscrn.c:186-201`), which claimed the point arm is strictly worse — it is not; it is worse on the
block band and better on the frame, and it is the reference's own filter.
