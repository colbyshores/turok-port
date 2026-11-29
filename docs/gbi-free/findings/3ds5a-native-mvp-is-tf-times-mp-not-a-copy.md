# 3DS-5(a) — the native MVP must be `tf × mp`, not a copy of `tf`: a selftest that failed on its first run caught both a stale copy and a transposed composition

**Iteration:** 117 · **Seam:** 3DS-5(a) — stereo replay-safety of the queued native draw ·
**Verdict:** closed on the arithmetic (device-boot selftest PASS, mono frame renders unchanged). The *visual*
stereo result is still a hardware-only observation — and this finding records **why the emulator cannot be the
oracle for it**, measured rather than assumed.

## The result, in one line

The native (GBI-free) 3DS draw now composes `mvp = tf × mp`, where `tf` is **the frame's own per-eye transform** —
the exact matrix `replayRange` uploads to the Fast3D arm's `sUniTransform` in the same pass — instead of a
re-derived copy of it; a boot-time numeric selftest asserts the three properties that makes true, and it **FAILED
on its first run**, catching two real defects that no existing probe could have seen.

## Why the change, beyond stereo

The queued native cmd (3DS-3b) stores **raw object-space vertices + the interpreter's `mp`**, and the MVP is
applied at *replay* time. That is the whole replay-safety argument (vault
`citro3d-display-list-stereo-replay-non-fast3d`): the second eye re-enters the same cmd with that eye's `tf`, so
two eyes come for free and no re-record is needed. It is also the argument *against* baking the MVP at record
time, which would freeze the left eye's parallax into both.

But the compose that existed hardcoded what `buildTransform(eyeSign 0, zoom 1)` was at the time it was written:

```
out.x = G.row1 , out.y = -G.row0 , out.z = (G.row2 - G.row3)*0.5 , out.w = G.row3
```

A copy of another file's matrix is a copy that can silently drift, and this one had, on two axes:

1. **Depth — already wrong before this turn.** `gfx_pc.cpp:2132-2138` emits the *final* pre-perspective
   `z = (z_orig - w)/2` itself for `PLATFORM_3DS` (the f24 far-plane cancellation fix), so `buildTransform`'s
   row 2 became a **pass-through** (`r[2].z = 1`). The copy still applied `0.5*(row2-row3)` — the same remap a
   **second** time, compressing native depth. Nothing had exercised it: both device probes (3DS-3b flat,
   3DS-4 textured) run with the depth test **off**, and the native path does not render the world yet.
2. **No terms for the stereo shear or the warp zoom** at all (`g_turok_warp_zoom`, `buildTransform`'s `zoom`).

Passing `tf` in deletes the class rather than the instance: there is now **one** definition of the transform, in
the file that owns the frame.

## The selftest, and what it caught

`tgfx_c3d_stereo_selftest()` (`port/src/tgfx_c3d.c`), run from `tgfx_init` on every boot — pure CPU, no draw, so
it runs on the device **and** in the emulator. It takes one non-symmetric `mp` and one off-centre vertex and
asserts, against `c = mp·v` computed independently in the test:

| | assertion | what a wrong implementation does |
|---|---|---|
| A | mono: `out == tf(0)·c`, in particular `out.z == c.z`, `out.w == c.w` | the double depth remap fails here |
| B | shear: adding `buildTransform`'s two row-1 terms moves `out.y` by exactly `sz·c.z + sw·c.w`, and touches nothing else | a shear placed on the wrong row/axis fails here |
| C | antisymmetry: negating the terms negates that delta exactly | a common-mode shift instead of parallax fails here |

**First run: `mono=3.3e+00 ... -> FAIL`.** Cause: the composition was written transposed
(`Σ_m tf[i][m]·g[0][m]` instead of `Σ_m tf[i][m]·g[m][j]`). With `mp = identity` the two forms are identical —
which is precisely the `mp` **both existing probes pass** (3DS-3b and 3DS-4 queue `mp = identity`, because the
point of those probes was placement and sampling, not a real camera). So this defect was invisible to every probe
in the tree and would have hit every real world draw. Second run, after the fix:
`mono=0.0e+00 shear dy=0.095300 want=0.095300 mouth=7.5e-09 asym=3.0e-08 -> PASS`.

**The transferable lesson:** a probe whose input is the *identity* verifies the plumbing and cannot verify the
algebra. Identity matrices are symmetric under the one operation matrix composition is most often got wrong.

## Why the emulator cannot be the oracle for the stereo half (measured)

`gfx_3ds.c:200` arms the right eye only when `osGet3DSliderState() > 0`; the port clamps Mandarine's garbage
reading to `0` (`gfx_3ds.c:199-201`). So on this emulator `gfx3dsStereoActive()` is **always 0**, no cfg key can
change that, and `end_frame` never runs the second `replayRange`. A green emulator run therefore says nothing
about stereo beyond "the mono arm still works" — which is exactly what it was used for here. This is vault
`3ds-emulator-masks-real-hardware-bugs` made concrete for this title: the honest status of the shear's *appearance*
is **hardware-open** (3DS-6), while its *arithmetic* is now pinned by a test that can fail.

## Deviation, stated plainly

`tgfx_c3d_apply_native_uv()` gained a fourth argument (`const void *tfm`, NULL = mono). The replay call site passes
`eyeTf` — the same matrix already in scope for the Fast3D arm — so the two arms cannot disagree about rotation,
shear or zoom within an eye. `c3d_native_tf_mono()` still exists for the non-replay entry point
(`tgfx_draw_mesh_mvp→c3d_native_draw_mesh`, which is not in the stream) and for the selftest; it is deliberately
*not* on the rendering path, so its drift cannot reach the GPU.

## Costs / limits

- One extra 4×4 multiply per native draw (16 muls per row × 4) at replay time, per eye — against the ~1 dp4/vertex
  the GPU does. Negligible; the PC arm also composes per draw.
- Verified: 3DS build green, emu `BOOT_OK`, frame 7,965 colours (baseline 7,972 — a different live frame, not a
  regression), boot.log selftest PASS. PC build green (no PC-side file touched: `tgfx_c3d.c` is `PLATFORM_3DS`,
  `gfx_citro3d.cpp` is 3DS-only).
- Still open in 3DS-5: (b) linear-memory discipline around `linearAlloc` (the bake worker on core 2 and this file
  both allocate; vault `3ds-linearalloc-has-no-lock-every-caller-must-take-the-same-one`), (c) enforcing "no 3DS
  claim without a device run" in the acceptance path (3DS-6).
