---
title: "3DS-6 — the census never described the captured frame: two accumulation windows and a call-counter index"
type: finding
status: accepted
created: 2026-11-30
updated: 2026-11-30
source: session
iteration: 150
confidence: high
project: turok
tags: [gbi-free, 3ds, citro3d, measurement-instrument, census, frame-lock, 3ds-6]
---

# 3DS-6 — the census never described the captured frame

**Box state: 3DS-6 still OPEN.** Nothing rendered changed. The edit is the `debug 1`-only 3DS census
(`port/src/tgfx_c3d.c`) plus a read-only accessor for the render-frame index (`port/src/turok_gfx.c`). But
this closes the instrument question iter 149 left open and invalidates one class of reading, so it has to be
written down before any further attribution.

---

## 1. The defect, measured on the shipped binary

`c3d_census_report()` was called at the end of **every native draw** and printed once per **60 calls**
(`static int s_calls; int f = ++s_calls; if (f % 60 != 0) return;`), and `s_cen`/`s_shd` were only zeroed
*inside* the print. The per-frame counters (`s_wrap_nr`, `s_near_skip`, `s_mip_nr`, `s_nfog_*`) are cleared
per **frame** in `tgfx_c3d_native_frame_reset()`. So one report's lines described **two different windows**,
and the report index `f` was a call counter that had no relation to the frame `capture_frame` writes.

The last boot before the fix, `warp 2000`, `turok.cfg capture_frame 300`:

```
[tgfx3ds] natshade f=2160 lit=307 of 2160 native draws shade=0.668 amb=0.242 dir=0.486
[tgfx3ds] bandc    f=2160 band=44 of 60 native draws (|ny|>=0.72)
[tgfx3ds] patchc   f=2160 cov=0 rect=0,280,44,320
```

`f=2160`, not `f=300`. **No census line ever described the frame the PPM was taken from** — every 3DS-6
attribution since iter 142 had to assume the scene was stationary across the ~1 s between the report and the
capture, and `cov=0` was read as an absence when it was a *different frame's* absence.

## 2. The fix: report at the frame boundary, on the frame that is captured

`c3d_census_report()` and `c3d_owner_dump()` are now called from `tgfx_c3d_native_frame_reset()`, i.e. after
the frame's draws have been staged and replayed, and they are **selected** rather than cadenced:

```
int rf = turokGfxRenderFrame();                 /* new accessor, port/src/turok_gfx.c */
int locked = g_cfg_capture_frame >= 0;
int want   = locked ? (rf == g_cfg_capture_frame) : 1;
if (g_cfg_debug && want) c3d_census_report();
```

`s_cen` and `s_shd` are cleared at the same boundary (`c3d_census_frame_clear()`), so **one report = one whole
frame**, and with `capture_frame N` set it is exactly frame N — the frame `turokGfxEndFrame` writes to
`frame_capture.ppm`. Unlocked, it reports every frame instead of every 60 draws (the diagnostic cadence is
kept, the mixing is not).

## 3. First whole-frame census, at the captured frame (verified)

`make -f Makefile.3ds` green, `tools/ralph_emu_check.sh --capture-out /tmp/iter150_B.ppm` → `BOOT_OK`, and
`boot.log` now carries exactly one census block, `f=300`:

```
census  f=300 draws=32 fullyOut=13 inPanel=19 verts=3723 w<=0=1.3% |x/w|>1=53.5% |y/w|>1=19.3% zNear=0.0% zFar=18.1% (raw zFar=98.7%)
natshade f=300 lit=4 of 32 native draws shade=0.705 amb=0.242 dir=0.530 nl=2 ambc=4d4428
bandc   f=300 band=23 of 32 native draws (|ny|>=0.72)
vmrect  f=300 vm=4 of 32 native draws (capture px x 0..48 y 280..344 of 240x400)
patchc  f=300 cov=2 rect=0,280,44,320
  0: mat=29/cc=13/lit=1/sh=0.605/z=-0.07440/zw=0.851199/fa=0.0/fc=0.0/fg=1
     stp=-0.4042,0.3230->0,20/tpp=0.61,0.19/txl=b99067@37,20/pred=913653/cn=199,95,206/fogc=505040
  1: mat=30/cc=13/lit=1/sh=0.521/z=-0.06504/zw=0.869903/fa=0.0/fc=0.0/fg=1
     stp=-0.6591,0.4864->0,31/tpp=0.18,2.70/txl=6f5027@10,30/pred=273d0a/cn=90,194,68/fogc=505040
```

## 4. What this immediately says, and what it retires

* **The frame is 32 native draws, not 60.** Every "`N` of 60 native draws" line in iters 129-149 was a
  **60-draw window ≈ 2 frames**, not a frame. Populations quoted as "44 of 60" must be re-read as
  "44 in a ~2-frame window"; the frame-true number is `23 of 32`. The *pixels* were always fine; the
  population grammar was not.
* **The patch rect has two covering draws, both `cc=13` and `lit=1`.** `mat 29` wins the depth test
  (`z=-0.0744` vs `-0.0650`). This is the first `cov>0` at that rect taken on the *captured* frame — iter 149's
  `cov=0` was the wrong frame, and iter 145-148's "coplanar unlit pair" was a sky draw (iter 149 §4).
* **Both covering materials sample at a NEGATIVE texcoord** — `stp=-0.4042,0.3230` and `-0.6591,0.4864` — so
  the shader's fetch lands on the clamp/mirror boundary: the reported level-0 texel is `txi=0` with
  `tpp=0.61,0.19` texel per capture pixel (magnification, ~1.6 px per texel). This is the concrete form of
  iter 149 §6's "which texel" question: the rect is *magnified*, and its uv runs off the texture's edge.
  The next probe is therefore not shading (both draws are lit but `pred` below is not their arithmetic) and
  not filtering (magnification is `tpp<1`): it is whether the reference arm's covering draw at the same pixel
  reads the **same texel** — i.e. whether the two arms' uv transforms agree at uv<0.
* **`pred` must not be read on this rect.** `pred` is exact only for the `cc=12` unlit pair (its own comment
  says so); both covering materials here are `cc=13 lit=1`, where `cn` is a signed **normal**
  (`199,95,206` ≈ `(-57,95,-50)`), not a colour. iter 148 used `pred` as evidence; on a lit draw that is
  arithmetic on a normal. Retire `pred` readings for any `lit=1` row.
* **`fa=0.0/fc=0.0/fg=1`** on both: the interpreter *and* the native arm agree there is no fog at that pixel
  (near field), so fog is not the rect's residual — one fewer live hypothesis, measured on the captured frame.

## 5. Disposition

* **Live:** the viewmodel rect's residual is a per-pixel texel difference on a *magnified, uv-off-texture-edge*
  surface (`stp<0`, `tpp<1`), with the covering draw now named on the captured frame.
* **Retired:** "`N` of 60 native draws" as a per-frame population; `pred`-based readings for `lit=1` rows;
  iter 149's `cov=0` at the rect (wrong frame).
* **Instrument contract, for the next reader:** a census line's `f=` is a **render frame index**, comparable
  with `capture_frame`, and the block it belongs to is one whole frame.
