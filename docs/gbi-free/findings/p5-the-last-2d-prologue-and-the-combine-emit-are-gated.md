---
title: "P5: the two emits that had to wait for the bar — the 2-D prologue's RDP state and the combine-mode switch — are now gated, and a fixed-arity no-op macro silently breaks the combine trick"
type: finding
status: active
created: 2026-11-30
updated: 2026-11-30
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free, s10, s2, p5]
---
# P5: the last two 2-D-layer emits are gated

## Finding

Two emitters that iter 303/304 deliberately left un-gated because a **surviving** GBI draw read
them are now behind `TUROK_GBI_DL`, with their **decision half kept**:

1. **`CGeometry__SetCombineMode`** (`src/PR/tengine/geometry.c:219`) — the ~60-case
   `turokEmitCombineMode(*ppDLP, a, b)` switch
   (`src/PR/tengine/geometry.c:238`-`src/PR/tengine/geometry.c:424`) no longer emits anything under
   `TUROK_GBI_DL=0`; `current_combine_mode = mode` (`src/PR/tengine/geometry.c:236`) survives, because that is
   what `turokMaterialFromSection` copies into every staged material
   (`src/PR/tengine/geometry.c:916`, `pOut->key.combine = (uint16_t) current_combine_mode`).
2. **`COnScreen__Init16BitDraw`** (`src/PR/tengine/onscrn.c:3896`) — `gDPPipeSync`,
   `gDPSetCycleType(G_CYC_2CYCLE)`, `gDPSetEnvColor`, `gSPTexture`, `gDPSetTextureLUT`,
   `gDPSetTexturePersp(G_TP_NONE)`, `gDPSetTextureFilter(G_TF_POINT)` are gated. Its two
   `CGeometry__Set*Mode` calls and its two native latches (`on16_env(255,255,255,opacity)`,
   `s_on16_tex_point = 1`) are **not** — that is the half the native 2-D path reads.

The rule both follow, and the reason they had to be second: **an emit that only feeds a *migrated*
consumer is deletable; an emit a *surviving* GBI draw consumes is state authority no matter how few
readers it has left.** `COnScreen__DrawBarGraphic`'s texrect was that survivor; iter 304 staged it
(`p5-the-bar-is-staged-and-the-gbi-2d-layer-is-complete.md`), and only then did these two become
dead weight.

### ★ The trap in the no-op form: the macro MUST be variadic

`turokEmitCombineMode` exists because a combine half is itself a **comma list of eight mux tokens**
(`G_CC_PASS2`, `lib/ultralib/include/PR/gbi.h:535`), and the whole trick works because those commas
reach `gDPSetCombineLERP`'s 17 parameters **as separators** (`gDPSetCombineMode` is a pure forwarder,
`lib/ultralib/include/PR/gbi.h:3107`). A fixed-arity no-op —

```c
#define turokEmitCombineMode(p, a, b)  ((void)0)     /* WRONG */
```

— therefore fails to compile: *"passed 17 arguments, but takes just 3"*. The `#else` branch must be
`#define turokEmitCombineMode(...) ((void)0)`. (This is the same measurement iter 303 recorded from
the other direction — forwarding *through* `gDPSetCombineMode` from inside the wrapper fails
identically.)

## Evidence

Gate neutrality, **same scene / same binary except the gate**, `TUROK_NATIVE=all`, `GFX=egl`
640x480, `TUROK_FPS=0 TUROK_TICK_FPS=0` (the scenario table is `tools/golden_capture.sh`'s, read by
`tools/golden_ab.sh`):

| scene | frame | AE (`=1` vs `=0`) | mae | max_delta | px >10/255 |
|---|---|---|---|---|---|
| `w0` | 120 | **0** | 0.000 | 0.00 | 0 |
| `pause` (menus + text) | 90 | **0** | 0.000 | 0.00 | 0 |
| `map` (gspL3DEX) | 200 | **0** | 0.000 | 0.00 | 0 |
| `tint` (S13) | 60 | **0** | 0.000 | 0.00 | 0 |
| `w6000` (the bar's own scene) | 120 | 65029 | 0.071 | 1.00 | **0** |

The `w6000` row is **not** this change: `AE 65029 / mae 0.070 / max_delta 1/255 / bad_px 0` is
byte-for-byte the pre-existing ±1-LSB dither residual recorded in iter 304
(`p5-the-bar-is-staged-and-the-gbi-2d-layer-is-complete.md`, suspect `tengine.c:1492`'s
colour/alpha dither pair). Both arms draw the bar through the staged path, so the number is
identical whether these two emits are compiled in or out.

Builds: `TUROK_GBI_DL=1` and `=0` both link clean (`GFX=egl`, 77 game TUs + 105 libaudio TUs).
3DS target: `tools/ralph_emu_check.sh --shot` → **BOOT_OK** (reached the game loop; boot.log ends
in `[gbdraw]` lines, i.e. the native draw path is live).

Note the default build is *not* touched by this change: under `TUROK_GBI_DL=1` the macro expands to
the identical `gDPSetCombineLERP` and every gated line is compiled in, so the GBI arm the A/B
instruments compare against is unchanged.

## Applies to

* P5 cleanup (this seam) and S2/S10; any Fast3D→native port deleting a GBI emit.
* The generalizable pair of lessons: (1) **gate the emit, keep the decision** — a `Set*Mode`-style
  function is usually *decision + emit*, and the decision is the HAL's input; (2) **a no-op wrapper
  around a macro that forwards comma-separated token lists must be variadic.**

## Implications

The `TUROK_GBI_DL=0` build now compiles out the whole 2-D GBI layer *and* the combine switch. What
`=0` still carries is the population the earlier classifications kept for a reason: the frame-level
state authority in `camera.c`/`romstruc.c`/`mantis.c` (the native marker handler reads the
interpreter's lights/lookat/fog/other-mode state), the MVP-authority `gSPMatrix` loads in `map.c`
and `particle.c`, and `tengine.c`'s remaining bucketed emits. Fast3D's unlink (the rest of P5) is
now bounded by those, not by the 2-D layer.
