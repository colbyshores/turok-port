---
title: "P5: the native-only build now renders itself — the mask is a BUILD default, not a runtime hope"
type: finding
status: active
created: 2026-11-30
updated: 2026-11-30
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free, p5, build-flag, native-only]
---
# P5: the native-only build renders itself

## Finding

`TUROK_GBI_DL=0` compiled the emits and the rasteriser away, so it produced a build with **no
renderer it could execute** — nothing consulted the build flag when choosing the path. The runtime
mask `g_turok_native` was hard-initialised to `0` ("Fast3D handles everything"), and Fast3D is
exactly what `=0` deletes. A native-only artifact therefore booted into a loop that drew nothing,
and nothing in the tree could tell you why: the mask was never announced, so "the arm did not run"
and "the arm ran and drew nothing" were the same observation.

Two changes make the flag a real configuration instead of a lever nobody pulls:

1. **The mask's initial value is the build flag.** `port/src/tgfx_common.c:36-39`:
   `#if TUROK_GBI_DL` keeps `0u` (the dev/A-B build, whose reference arm requires Fast3D), and
   `#else` starts at `TGFX_SEAM_ALL`. This is a *build-time default*, not runtime policy: the env
   var / `turok.cfg native <mask>` parser still runs afterwards and still wins, so the A/B
   instruments are untouched. Confirmed by construction and by the `=1` preprocessed/object
   identity below.
2. **There is a build target that produces such an artifact.** `Makefile.3ds:247-258`
   (`make -f Makefile.3ds native-only`) force-cleans and builds `TUROK_GBI_DL=0`. The clean is
   load-bearing: objects are keyed by source path only, so a stale `=1` object would be linked
   into a `=0` tree and the result would be neither configuration.

**★ The trap this closed is not "the flag was unused" — it is that the cfg key already contains
`native 0`.** `turokCfgNativeMask()` returns `"0"` by default (`port/src/config.c:135`), and
`tgfx_native_init` deliberately skips `mask_parse` for a `"0"` string (`port/src/tgfx_common.c:141-147`),
so the build default survives on a device whose SD card holds a play-build cfg. A future reader who
"tidies" that `strcmp(e, "0") != 0` guard into an unconditional parse will make every native-only
build black on exactly the consoles with a cfg file — the shipped case.

## Evidence

**The `=0` native-only PC build draws, and draws the same frame as the `=1` native arm.** GFX=egl,
320×240, `TUROK_FPS=0 TUROK_TICK_FPS=0`, `TUROK_WARP=0`, capture frame 120, golden-capture env
(`env -u DISPLAY`; a plain DISPLAY-set capture is black for *both* arms — a harness artifact, not a
gate effect):

| arm | distinct colours | mask |
|---|---|---|
| `TUROK_GBI_DL=0`, no `TUROK_NATIVE` (build default) | 17050 | ALL (from `#else`) |
| `TUROK_GBI_DL=1`, `TUROK_NATIVE=all` | 17050 | ALL (from env) |

`=0` vs `=1` at native-all: **mae 0.0000, bad(>10/255) 0.0000 %, max_delta 0** — byte-identical.

**The `=1` A/B instrument is unaffected.** `tools/golden_ab.sh --mask all --only w0` on the tree
builds and reports `mae=0.91 bad_pct=0.0000 max_delta=18 PASS` — the same numbers the previous turn
recorded, i.e. the reference arm still renders the GBI path.

**The native-only 3DS artifact builds, boots and renders.** `make -f Makefile.3ds
BUILD=build_3ds_native TUROK_GBI_DL=0 all` → `build_3ds_native/turok.3dsx` (1 153 752 B, rc=0);
`tools/ralph_emu_check.sh --no-build --dsx build_3ds_native/turok.3dsx --shot /tmp/p5native_3ds.png`
→ **BOOT_OK**, and the shot's non-black region is a 426×255 px game band (x 427–853, y 231–486)
with **6845 distinct non-black colours** — a rendered scene, not a blank screen. The SD copy the
launcher booted is `sha1 d3aba3c4…4530`, identical to the artifact.

**★ The device cfg already exercises the trap:** the staged `sdmc:/3ds/turok/turok.cfg` contains
`native 0` (and `warp 2000`, `nativedrawprobe 0`, `nativemip 0`, `nativeshade 0`). The boot
therefore proves the `"0"`-is-not-an-override guard is load-bearing: with the build default it
renders, and an unconditional parse would have selected black.

## Applies to

`P5 cleanup` / `P5 acceptance` — and any port that keeps a runtime seam mask with a compile-time
"delete the fallback" flag. The rule: **when the build flag deletes the fallback, the fallback's
mask must be a build default too, and the artifact that exercises it must exist as a target.**
Otherwise the flag is decorative and the first native-only build is black with no diagnostic.

## Implications

- `P5 cleanup`'s build-flag half is now real. `P5 acceptance` remains: measure the full golden
  scene set on a native-only build and flip the shipped `release`/`archive` pipeline to it.
- **Next, small and owed:** a native-only build should *announce* its build-time default
  (`"[tgfx] native-only build (TUROK_GBI_DL=0): mask defaults to ALL"` through `plat3dsBootLog`),
  because today the device log shows no `[tgfx] native mask` line when set() is never called —
  silence must not be the only evidence that the arm is live.
- The clean-before-build requirement is a property of the Makefile's object keying, not of this
  change; any future `-D` that changes the object ABI needs the same treatment (the PC leg keys on
  `TUROK_OUT`, and the loop's `/tmp/turok_ralph` is a single dir — a `TUROK_GBI_DL` flip there
  needs a fresh `TUROK_OUT` too).
