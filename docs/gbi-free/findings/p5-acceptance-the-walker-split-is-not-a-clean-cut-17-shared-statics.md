---
title: "P5 acceptance: the 'move the walker into its own TU' plan is a 17-object shared-state header, not a cut — measured, so the plan changes before any code moves"
type: finding
status: active
created: 2026-12-02
updated: 2026-12-02
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free, p5, acceptance, refactor-sizing]
---
# P5 acceptance: the walker split is not a clean cut

## Finding

Iter 326 called the next step *"move that function (with `rsp` minus `loaded_vertices`) into its
own translation unit and drop `gfx_pc.cpp` from the native-only link"*. This turn measured what
that move actually costs **at the configuration it has to happen in (`TUROK_GBI_RASTER == 0`)**
before moving a line, and the answer changes the plan: the state-only walker is welded to the
backend plumbing by **17 file-scope objects**, so "its own TU" is an internal shared-state header,
not a cut along a seam.

Method (reproducible, no build): strip every `#if TUROK_GBI_RASTER … #endif` block from
`port/fast3d/gfx_pc.cpp` (the `=0` text), then intersect the file-scope objects the
`gfx_run_dl`+frame region references against those the remainder references.

| measure | value |
|---|---|
| lines of `gfx_pc.cpp` left at `RASTER == 0` | **2 116** (of 4 584) |
| file-scope objects declared in that text | 20 |
| …touched by the walker + frame-entry region | **18** |
| …exclusive to it (moves with no exposure) | **1** (`s_bk_frame_clear_pending`) |
| …shared with the remainder (needs an internal header) | **17** |

The 17: `color_combiner_pool`, `tex_upload_buffer`, `gfx_prev_dimensions`,
`game_renders_to_framebuffer`, `game_framebuffer`, `game_framebuffer_msaa_resolved`,
`s_using_internal_res`, `dropped_frame`, `gfx_wapi`, `gfx_rapi`, `segmentPointers`, `fbActive`,
`active_fb`, `framebuffers`, `s_txr_env`, `s_txr_frame`, `s_dlcount_env`.

They are shared for a reason that is not incidental: the walker *is* the frame's driver. It opens
and closes the backend frame (`gfx_wapi`/`gfx_rapi`), owns the framebuffer selection the native arm
replays into (`active_fb`, `fbActive`, `game_framebuffer*`), resolves the segment table the markers
dereference (`segmentPointers`), and flushes the texture upload buffer. A TU split therefore has to
publish that state — i.e. write an internal header for a file that today is a single coherent
"frame + backend driver + marker tee" unit.

## Evidence

Preprocessed-text census (script in the finding body above), plus the artifact measurements banked
in the two prior findings, unchanged by this turn:

- `build_3ds_native/turok.elf` already excludes the entire rasteriser family
  (`gfx_sp_*`, `gfx_dp_*`, `gfx_import_texture`, `gfx_texture_cache_lookup`, `gfx_generate_cc`,
  `gfx_run_dl` ids) — iter 324/326 `arm-none-eabi-nm` census.
- `gfx_pc.cpp.o` at `=0` shrank 40 840 → 15 944 text (`-Wunused-function` census, iter 317/318) and
  130 544 → 126 422 BSS (iter 327's `loaded_vertices`), and iter 327 left "the remaining `rsp` BSS
  is genuinely state-half".

Reproduce the census:

```sh
python3 - <<'EOF'
import re
lines=open('port/fast3d/gfx_pc.cpp').read().split('\n'); out=[]; st=[]
for l in lines:
    s=l.strip()
    if re.match(r'#if\s+TUROK_GBI_RASTER',s): st.append(1); continue
    if re.match(r'#if',s): st.append(0)
    if re.match(r'#endif',s):
        if st: st.pop()
        continue
    if re.match(r'#else',s): continue
    if not any(st): out.append(l)
src='\n'.join(out)
i=src.index('static void gfx_run_dl(Gfx* cmd)')
w,o=src[i:],src[:i]
print(len(out),'lines;',[n for n in re.findall(r'^static [^;(]*?\b(\w+)\s*(?:\[|=|;)',src,re.M)
      if re.search(r'\b'+n+r'\b',w) and not re.search(r'\b'+n+r'\b',o)])
EOF
```

## Applies to

`P5 acceptance` conjunct 2 ("Fast3D not linked into 3DS release build"), and any GBI-removal port
whose final step is *"delete the interpreter, keep the marker tee"*: the tee and the backend
plumbing are the same unit, and the vault's Seam-3 pattern
(`30-architecture/patterns/gbi-interpreter-native-gpu-migration-seams.md`) already says so — the
TEE is a capture instrument that lives *inside* the frame driver, so it cannot be lifted out of it
without lifting the driver.

## Implications

1. **Conjunct 2 is true of the interpreter and only of the interpreter.** What a "no Fast3D" claim
   can honestly assert today: no RSP/RDP rasteriser symbol is linked (measured), the oplist is
   state+markers only (2 146 cmds/frame at w0), and the residue is 12 functions of which 9 are
   plumbing the *native* path calls (`gfx_init`, framebuffer/mipmap/copy, texture-cache
   invalidation, the two 2-D rect publications) and 3 are the tee's entry points.
2. **The remaining engineering is therefore a naming/packaging task, not a deletion:**
   `gfx_pc.cpp` at `=0` should become `gfx_frame.cpp` (driver + marker tee), which needs the 17
   objects behind an internal header. Sizing: one cross-file header + ~17 `extern` declarations +
   a moved region of ≈2 100 lines. That is a multi-turn refactor for a link-map cosmetic, and it
   must not be started half-way (a partially moved region with duplicated statics links *both*
   copies, which is worse than the status quo).
3. **The gate that matters is unchanged and is BLOCKED:** flipping the shipped `release`/`archive`
   pipeline to `TUROK_GBI_DL=0` ships the parked world-shading residual (3DS `all` row
   `mae 6.9673 / bad_pct 29.48 %`, `HANDOFF-3DS6.md`). That is a device verdict or a user call, not
   a headless one.

## Second half of this turn: conjunct 2 is now a MECHANICAL gate, not prose

`tools/check_no_fast3d.sh <elf>` runs the census above as an assertion, in two parts:

1. **no rasteriser symbol linked** — the RSP/RDP emulation bodies (`gfx_sp_vertex|tri1|tri4|line3d|
   pop_matrix|movemem|moveword|texture|geometry_mode`, `gfx_dp_*`, `gfx_import_texture`,
   `gfx_texture_cache_lookup`, `gfx_generate_cc`, `gfx_lookup_or_create_shader`,
   `gb_material_snapshot`, `gfx_lerp_vtx`, `gfx_compute_depth_state`);
2. **the residue stays inside the declared contract** — the 12 functions + the 3DS window manager
   (`gfx_3ds*`) + the Citro3D backend (`gfx_citro3d*`, incl. its shader blob) + the published data
   words. Anything else beginning `gfx_` is reported as an *undeclared* dependency and fails.

**Two defects the gate itself had to be cured of, both instructive:**

- **Anchored patterns found 0 hits on the `=1` control ELF.** `gfx_pc.cpp`'s functions are C++
  *statics*, so `nm` names them mangled (`_ZL11gfx_sp_tri1hhhb`); `^gfx_sp_tri1$` matches nothing,
  and a gate that matches nothing passes everything. Fixed by matching the base name anywhere in
  the symbol — verified by the control: the `=1` build now FAILs with **11** rasteriser symbols.
- **The obvious pattern over-matched the tee.** `gfx_run_dl` (the tee's own body), `gfx_sp_matrix`
  (publishes the rotation-invariant 2-D classification), `gfx_flush` (upload flush) and
  `gfx_dead_state_word` (the census instrument) all *sound* raster-y and all survive legitimately;
  `nm` shows `gfx_run_dl` + three of its block-local statics in the native ELF. Flagging them would
  make the gate unfalsifiable-by-construction. They are excluded explicitly, with the reason in the
  script.

Verified on the two artifacts that exist:

| ELF | rasteriser hits | verdict |
|---|---|---|
| `build_3ds_native/turok.elf` (`TUROK_GBI_DL=0`) | 0 | **PASS** (12/12 residue inside the contract) |
| `build_3ds/turok.elf` (`=1`, the A/B dev build) | 11 | **FAIL** — the control that proves the gate can fail |

Caveat, stated rather than hidden: both ELFs are the iter-327-era artifacts on disk; the gate is
written to be run against a *freshly built* `native-only` ELF (`make -f Makefile.3ds
native-only`), and the numbers above are its smoke test, not a re-measurement of the tree.

## Re-measurement (iter 329): the gate holds on a CURRENT tree, its control fails, and the artifact boots

Iter 328 closed with a caveat — *"both ELFs are the iter-327-era artifacts on disk; the gate is
written to be run against a freshly built native-only ELF … the numbers above are its smoke test,
not a re-measurement of the tree."* That caveat is now discharged, and conjunct 2's residual gap is
narrowed from "unmeasured" to one build-pipeline line.

Freshness first, because a stale link is exactly how this box has been mis-scored before:

| object | mtime |
|---|---|
| `port/fast3d/gfx_pc.cpp` (the newest source in `src/`+`port/`) | 13:06:35 |
| `build_3ds_native/obj/port/fast3d/gfx_pc.cpp.o` | 13:06:45 |
| `build_3ds_native/turok.elf` | 13:06:54 |

The ELF postdates its newest source **and** its own object, so the census below describes the tree
at HEAD, not an older build.

**Conjunct 2, code half — `tools/check_no_fast3d.sh`, both directions:**

| ELF | rasteriser symbols | residue | undeclared `gfx_*` | verdict |
|---|---|---|---|---|
| `build_3ds_native/turok.elf` (`TUROK_GBI_DL=0`) | **0** | **12 / 12** in the contract | none | **PASS** |
| `build_3ds/turok.elf` (`=1`, control) | **11** | 12 / 12 | 1 | **FAIL** |

The control's 11 are the mangled C++ statics one expects (`_ZL11gfx_sp_tri1hhhb`,
`_ZL21gfx_dp_fill_rectanglellll`, `_ZZL13gfx_sp_vertexjjPK3VtxE2_c`, …), so the gate is falsifiable
against the artifact that *has* the property — the failure mode iter 328 had to cure. Its single
undeclared word is `gfx_detail_textures_enabled`, a Fast3D-only flag that is absent at `=0`; it is
named here so a later reader does not "fix" the gate by adding a raster-side symbol to the allowed
list.

**Conjunct 2, does the artifact actually work — not a link-map trophy.**
`tools/ralph_emu_check.sh --no-build --dsx build_3ds_native/turok.3dsx` →

```
boot.log last line: [tgfx3ds] vmd #3 d=33 f=52 mat=33 cc=13 nst=3 fog=1 blend=1 at=1 lit=1 …
VERDICT: BOOT_OK
```

— i.e. the marker tee replayed a *native* draw record (`vmd`), the frame is not black (8.9 % of the
1280×960 capture is above the near-black threshold, max channel 196), and the Fast3D-free build
reaches the game loop. The `=0` configuration is therefore runtime-viable, not just linkable.

**What is still open, and why it is NOT a code task.** The shipped pipeline (`Makefile.3ds:270`
`release`, `:286` `archive-upload`) still builds the default `=1`. Flipping it is not a cosmetic
flag: `port/src/tgfx_common.c:38` makes the `=0` build start with `g_turok_native = TGFX_SEAM_ALL`
(while `:36` the `=1` build starts at `0`, i.e. the GBI renders), so a native-only release swaps the
console's renderer and ships the native path's 3DS residual (`docs/gbi-free/ab/AB-3DS.md:525`, the
`all` row `mae 6.9673 / bad_pct 29.48 %`; the frozen standing numbers and the gate live in
`docs/gbi-free/HANDOFF-3DS6.md`). That is a device verdict or an explicit product call — the P5
acceptance box is therefore left unticked with a `BLOCKED:` line naming it, rather than ticked on
the strength of an artifact `release` does not build.

**Transferable rule.** A "configure a build to prove X is gone" acceptance has two independent
halves and they need different evidence: (i) the *census* must be run on an artifact proven newer
than its sources (mtime chain, not faith) and on a control that must fail; (ii) the *artifact* must
still do its job (boot + a non-empty frame), or the census is describing a binary nobody would run.
