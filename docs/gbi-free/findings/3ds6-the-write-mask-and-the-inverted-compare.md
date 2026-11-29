---
title: "3DS-6 — the eraser was the write mask and an inverted compare, not the TEV chain"
type: finding
status: accepted
created: 2026-11-29
updated: 2026-11-29
source: session
iteration: 128
confidence: high
project: turok
tags: [gbi-free, 3ds, citro3d, native-draw, depth-state, write-mask, measurement, attribution, 3ds-6]
---

# 3DS-6 — the eraser was the write mask and an inverted compare, not the TEV chain (iter 128)

**Box NOT ticked, and this is the iteration that says why.** The native Citro3D arm now rasterizes the world
and writes its colour — but 3DS-6's acceptance is the parity gate (`mae` + visible coverage), and the fixed arm
still reads `mae 19.89 / max_delta 156 / bad_pct 78.50 %` against the Fast3D reference (§1). What changed is
that the comparison is now *meaningful*: before, "the plan erases the world" and "the plan paints the backdrop
colour" were the same 483-colour frame. The named next defects are in §6. Three iterations
(Iter 126 → 127 → 128) attributed a flat panel to, in turn, "the transform", "the TEV chain" and finally —
by measurement — **two independent defects in how the plan maps to PICA state**. Both are one-token bugs in
`c3d_mat_apply`, and both had to be fixed: each one alone rejects every native fragment.

Everything below is a measurement from a boot-log line or a captured frame. Where something is *not*
measured it says so.

---

## 1. What the panel looked like, and what it looks like now

`warp 2000`, `capture_frame 300`, top panel 240×400, one binary per arm:

| arm | unique colours | mean RGB | mean luma | notes |
|---|---|---|---|---|
| A — Fast3D reference (`native` empty) | 7396 | 68.8 / 70.2 / 50.5 | 63.16 | the interpreter |
| B — native world, **before** this iteration | **483** | 80.9 / 80.5 / 63.9 | 74.8 | one flat fill, modal (82,82,65) 66.6–72.5 % |
| B — native world, **after** this iteration | **4390** | 81.9 / 80.3 / 64.5 | 75.55 | terrain, rock, sky silhouette — see the PNG |

`A` vs `B` is still **mae 19.8918, max_delta 156, bad_pct 78.5021 %** — parity is *not* claimed. The point of
this iteration is that the arm is now measurable at all: before, an "erased" world and a world painted
exactly the backdrop colour were the same picture.

Captures (kept in `/tmp` for this session; the loop re-captures rather than trusting stored goldens):
`iter128_A_fast3d.ppm` (A), `iter128_FINAL.ppm` (B, final build — identical to `iter128_D_mask.ppm`, so the
fix is deterministic across boots), and the flat arms `iter128_stagedump/−m10/−m11/−m12`.

---

## 2. The probes, and which cells of the matrix were actually missing

The instrument set is `turok.cfg nativedrawprobe`, applied to the world's **own** `NATF_WORLD` draws in
stream order (mode 9 and up), each logging that it fired so "no probe colour" can never be read as "the
probe never ran".

| mode | what it changes | result at `warp 2000` |
|---|---|---|
| 6/7/8 (iter 127) | world plan + flat TEV, cull/depth relaxed in combinations, **drawn at the end of the frame** | 0 % / 0 % / 80.32 % blue — the instrument measured itself |
| 9 (iter 127) | flat TEV **in stream order**, cull + depth relaxed | **79.13 % red** ⇒ geometry, transform, viewport, queue, texture bind all reach the GPU |
| 10 (this iter) | TEV → `REPLACE(TEXTURE0)`, **shipped** depth + cull, alpha test dropped | flat (483 colours, 66.6 %) |
| 11 (this iter) | flat red TEV, cull off, **depth test ON with compare ALWAYS**, mask `GPU_WRITE_DEPTH` | flat (483 colours, 72.48 %) — `mae 0.0006` against the failing shipped arm |
| 12 (this iter) | shipped plan, mask corrected to `GPU_WRITE_ALL`, compare put **back to GEQUAL** | flat (485 colours, std 5) |

Mode 10 sharpened the question (the texel path alone does not paint) and mode 11 answered it by accident.

---

## 3. Defect 1 — `GPU_WRITEMASK` is a bitfield, so `GPU_WRITE_DEPTH` means "depth **only**"

`/opt/devkitpro/libctru/include/3ds/gpu/enums.h:227-231`:

```c
	GPU_WRITE_ALPHA = 0x08, ///< Write alpha.
	GPU_WRITE_DEPTH = 0x10, ///< Write depth.
	GPU_WRITE_COLOR = 0x0F, ///< Write all color components.
	GPU_WRITE_ALL   = 0x1F, ///< Write all components.
```

`c3d_mat_apply` passed `p->depth_write ? GPU_WRITE_DEPTH : GPU_WRITE_COLOR` — reading the enum name as a
boolean "depth: yes/no". It is a mask over *which buffers a fragment may write*, so every depth-writing
material told PICA to write **depth and mask the colour off**. The world was fully transformed, clipped,
depth-tested and TEV-evaluated on silicon and then discarded at the framebuffer merge: an invisible draw that
still occludes, which is why depth-relaxing probes kept changing what the *other* content did.

The Fast3D path has the correct rule twelve lines away — `gfx_citro3d.cpp:2614`,
`cmd->depthMask ? GPU_WRITE_ALL : GPU_WRITE_COLOR` — which is what the plan now mirrors (`tgfx_c3d.c:1505`).

**How it was proven.** Mode 11 replaces the TEV with a flat red and turns the depth compare into `ALWAYS`,
so no fragment can be rejected, and passes the *plan's own* `GPU_WRITE_DEPTH` mask: the frame is the failing
arm's frame to within `mae 0.0006 / bad_pct 0.047 %`. The override was written to test something else (the
compare) and reproduced this bug instead — which is the strongest form of the evidence: two independently
built code paths, one deliberate, one accidental, same frame.

## 4. Defect 2 — the compare function was inverted relative to this port's own rule

`c3d_mat_apply` emitted `s_dp_cmp ? GPU_GEQUAL : GPU_LEQUAL`, with the comment "default GEQUAL, as the
Fast3D path seeds". **GEQUAL appears nowhere in the Fast3D 3DS backend.** It derives
`!compare ? GPU_ALWAYS : (decal||inter||src_prim) ? GPU_LEQUAL : GPU_LESS` (`gfx_citro3d.cpp:2606-2616`), in a
depth space where the eye target is cleared to `0xFFFFFFFF` = far (`gfx_citro3d.cpp:3667`) and the map is
`window = z_ndc + 1` (`gfx_citro3d.cpp:2626`). `GEQUAL` keeps a fragment only when its depth is **>=** the
buffer's, so on a far-cleared buffer the first cover of every pixel is rejected.

**Proven, not argued.** With defect 1 fixed (mask `GPU_WRITE_ALL`) and everything else shipped, mode 12 puts
the compare back to `GEQUAL`: 485 colours, std 5.0 — the flat backdrop again. So the two were independent
erasers; fixing only the mask would have left the arm blank and the search would have moved to the wrong
subsystem.

`depth_func` and `depth_zoff` are now resolved at **plan** time (`tgfx_c3d.c:1224-1225`) for the same reason
every other plan field is: replay is pure playback. `depth_zoff` is `1.0`, and `1.0 - 0.0015` for a
`ZMODE_DEC` decal (`gfx_citro3d.cpp:2625`) — the reason to carry it at all is that the native arm used to
**inherit** the map, and the mid-frame viewmodel clear quad leaves it at `(0, 1)` i.e. window depth 1.0 for
every fragment (`gfx_citro3d.cpp:3088`). Programming it also removed the dependency on what preceded the draw.

**Not reproduced yet, stated so it isn't forgotten:** the `ZMODE_DEC` / `ZMODE_INTER` / `src_prim` → `LEQUAL`
branch. The native seam carries test/update/compare and no z-mode, so a decal drawn natively compares with
`LESS` where Fast3D would keep the first fragment. That is the next refinement, not a hidden assumption.

## 5. Also changed, and honestly unmeasured: the cull face

`c3d_plan_build` used to pass `GPU_CULL_BACK_CCW` when the material carries `TGFX_MF_CULL_BACK`. It now passes
`GPU_CULL_NONE` (`tgfx_c3d.c:1240`), because that is what **every other draw in this port** does — Fast3D
culls in clip space on the CPU (`gfx_pc.cpp:1911-1944`, the screen-space cross product) and leaves
`C3D_CullFace(GPU_CULL_NONE) // Fast3D handles winding` (`gfx_citro3d.cpp:3321`).

**Its independent necessity is NOT measured.** Mode 9 relaxed cull *and* depth and painted, which only says
cull was not the sole cause. The cheap test exists and is worth a boot before this is called settled:
restore `CULL_BACK_CCW` with defects 1+2 fixed (probe mode 13). If the world still paints, `CULL_NONE` is a
deviation that should be replaced by a real CPU cull stage in the native path (parity + fill-rate); if it goes
blank, the port's own "PICA winding is not the game's winding" note applies to the native arm verbatim.

---

## 6. What the fixed arm still gets wrong — the next defect, already measured

The boot log prints the resolved plan for the first three native draws. `mat 1`:

```
[tgfx3ds]  mat prim=000000ff env=ffffffff fog=000000 fa=191 cyc2=1 lit=0 texgen=0
[tgfx3ds]   st2 rgb f=4 s=14,15,14 o=0,0,2 c=9 a f=0 s=15,15,15 o=0,0,0 c=0 cv=bf000000
```

`st2` is the appended fog stage: `INTERPOLATE(CONSTANT(FOG), PREVIOUS, CONSTANT.a)`, factor = constant alpha
`0xBF/255 = 0.75`, i.e. `out = 0.25 * prev`. The constant is **black** (`cv=bf000000`), and the reference
frame's fog/backdrop colour is **(82,82,65)** — that is exactly arm A's modal colour, and exactly what the
native arm painted when it painted nothing. So the native world is being mixed 75 % toward black where the
interpreter mixes toward a warm grey. That is consistent with what the capture shows (arm B's darkest modal
is (48,49,41) while a minority of unfogged draws stay bright at (97,95,75): `97 * 4 = 388` is impossible as a
fogged source, so those pixels are *not* fogged and the fogged majority carries the 0.25× gain).

`fog=000000` means `s_fog_rgba` was `(0,0,0)` when the plan was built, i.e. `tgfx_set_fog` was called with a
black `rdp.fog_color` (`gfx_pc.cpp:3377-3378`). Whether that is a genuine black fog colour at this level, a
record-order problem (the marker before the game's `gDPSetFogColor`), or the wrong field being read is the
next instrument's question: print `rdp.fog_color` and `rsp.fog_mul/fog_offset` at the marker and compare with
the interpreter's own fog state for the same draw. **Do not "fix" the fog by guessing a colour** — the
reference value is on screen to be measured.

Two smaller open items carried from earlier iterations, both now testable against a visible world:
`lit=0` on all three draws (the vshader feeds the raw shade attribute), and `tex=1` while `cc=12`'s stage 0 is
`INTERPOLATE(TEXTURE1, TEXTURE0, PRIMARY)` — the native path only ever binds unit 0, so the question "what
does unit 1 sample?" is now a parity question rather than a visibility one.

## 7. Method notes worth carrying

* **A probe must be able to fail, and must say it fired.** Every mode logs one line. Modes 6–8 "measured the
  instrument" (end-of-frame depth); mode 11 was written for the compare and caught the mask. Both are the
  same lesson from opposite directions: the value of a probe is the alternative it rules out, not the colour
  it paints.
* **A name is not a meaning.** `GPU_WRITE_DEPTH` reads like a boolean and is a bit (`0x10`); the sibling
  `GPU_WRITE_ALL` (`0x1F`) is the only token whose absence of ambiguity makes the family legible. When a
  one-line fix explains an entire "nothing renders" class, re-read the API's own header rather than the
  call site's comment — the comment here ("as the Fast3D path seeds") had been wrong for two iterations and
  sent the search into the TEV chain.
* **Iter 127's conclusion had to be withdrawn.** "The TEV stages it programs are what produce the flat
  backdrop" is falsified: with the state fixed, the same TEV chain paints the level. It was reached from
  mode 9, which relaxed *two* state variables (cull and depth) and inferred the rest. One variable per arm,
  and the eraser is the variable that was *changed*, not the one that was left alone.
