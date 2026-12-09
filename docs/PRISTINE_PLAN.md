# PRISTINE_PLAN — Turok port cleanup track

Planner output, read-only analysis. Nothing was edited, committed, removed or sent to a device.

- Snapshot: 2026-12-08 13:12 MST. Code read at `perf/o3ds-60fps` @ `6a76401` in `/tmp/kilo/wt_perf`.
- Repo state moved while this was written (worktrees `wt_instr2`, `wt_p09` and branches `perf/instr2`,
  `perf/item09-matsplit` appeared; `feat/audio-hw` advanced). **Every line number below is a locator, not an
  address: re-grep the symbol before editing.** Re-run the step-5 commands before removing anything.
- Scope: the five approved steps. The C++ conversion is not planned here (appendix A lists what would hurt it).
- Evidence labels: **[verified]** = a command in this session showed it; **[inferred]** = reasoned from
  what was read, the brief tells the implementer how to confirm it.

Contents: 0 headline · 1 conventions · 2 gates · 3 step 1 (cfg/env) · 4 step 2 (dormant paths) ·
5 step 3 (comments) · 6 step 4 (split) · 7 step 5 (repo clutter) · 8 briefs · 9 schedule vs perf waves ·
10 things found that are not cleanup · appendix A (C++ readiness) · appendix B (how the numbers were made)

---

## 0. Headline

| | today | after the track | delta |
|---|---|---|---|
| hand-written `port/` (src, include, fast3d; no glad) | 29,060 lines | ≈ 19,000 | **≈ −10,000 (range −9,000 to −11,500)** |
| `port/fast3d/gfx_citro3d.cpp` | 4,603 | ≈ 1,300 in 5 slices | −3,300 |
| `port/src/tgfx_c3d.c` | 6,556 | ≈ 3,500 in 12 slices | −3,050 |
| `port/src/tgfx_gl.c` | 3,119 | ≈ 2,300 in 8 slices | −800 |
| `port/fast3d/gfx_opengl.cpp` | 1,721 | ≈ 520 | −1,200 |
| `port/src/tgfx_common.c` | 1,786 | ≈ 1,350 in 6 slices | −440 |
| `port/src/config.c` | 806 | ≈ 330 | −475 |
| `turok.cfg` lines written to a player | 66 fprintf lines (60 numeric keys + `native` + binds) | 18 keys + binds | −43 keys |
| `getenv(` sites (`port/` + `src/PR/tengine/`) | 191 sites, 133 names | 1 site (one table of ≈ 55 names, 65 if the bake stays), none in the engine | −190 sites, ≈ −78 names |
| journal markers in `port/` (`iter N`, `3DS-N`, `★`, `PD failure`, `GBI-free`) | 1,344 | 0 (ratcheted by a gate) | −1,344 |
| same markers in `src/PR/tengine/` port edits | 207 | 0 | −207 |
| 3DS `.bss` | 18.99 MB | ≈ −5.4 MB identified (§4.6) | measured by briefs D8, D3, D2 |

Optional on top: retiring GBI-era tools (≈ −1,700 lines, coordinator decides) and the Phase-5b offline
bake (≈ −800 C lines, −1,550 tool lines, owner decides).

The three biggest facts behind those numbers, all **[verified]**:

1. `struct GfxRenderingAPI` has 41 slots; **9 are ever called** (all from `port/src/tgfx_frame.c`). The other
   32 slots keep a complete, unreachable Fast3D backend alive in both `gfx_citro3d.cpp` (≥ 1,728 lines of
   function bodies, incl. the 629-line `gfx_citro3d_draw_triangles`) and `gfx_opengl.cpp` (≥ 1,093 lines).
2. The 3DS census/owner/patch machinery (`tgfx_c3d.c` :4092–:5221, 1,130 contiguous lines plus call sites)
   compares the native arm against a "reference arm" that no longer exists.
3. `turokConfigSave` writes every key it knows. The owner's own `turok.cfg` in the main tree carries
   `nativefogscale 100`, `mpflip 0`, `native 0`, `linstress 0` and 30 more diagnostics.

---

## 1. Conventions to adopt (derived from forsaken, mdk-sdl, t2k)

Each rule names the sibling evidence. Where the siblings disagree or Turok must deviate, it says so.

### 1.1 Source layout

| Rule | Sibling evidence | Turok application |
|---|---|---|
| A big backend is **one translation unit assembled from `NN_concern.inc` slices**. Slices have no include guards and no includes of their own; the include order is load-bearing; the Makefile compiles `*.c`/`*.cpp` only. | `forsaken/forsaken_3ds/src/rendering/render_c3d.cpp` (98 lines, 13 slices, 106–478 lines each); `mdk-sdl/mdk_3ds/src/render/renderer_c3d.cpp` (129 lines, 20 slices); `t2k/t2k_3ds/src/rendering/renderer_c3d.cpp` (104 lines, 10 slices) | `port/src/tgfx_c3d.c` stays as the host file; slices go to `port/src/c3d/`. Same for `gl/`, `common/`, `present/` (§6). `Makefile.3ds` uses `$(wildcard port/src/*.c)`, so a subdirectory of `.inc` files is invisible to it. |
| The host file is short: design header, system includes, then the slice includes with one line each. | 98 / 129 / 104 lines | Target ≤ 130 lines per host file. |
| Every slice opens with the same header: name, "part of X (single translation unit)", one paragraph of scope, "not a header; order is load-bearing". | forsaken `/* === NN_name.inc -- part of render_c3d.cpp (SINGLE TRANSLATION UNIT). … */`; mdk 3-line `//` header; t2k 11-line header | Use the forsaken `/* */` form (Turok is C). |
| The split is proven free. | mdk: "byte-identical (disassembly md5)"; t2k: "THE SPLIT IS PROVABLY FREE"; forsaken `tools/verify_identical.sh` | Port `verify_identical.sh` first (brief G0). A split commit must be object-identical. |
| No stated maximum file size in any of the three. Platform medians 212 / 254 / 387 lines; largest slices 478 / 1,310 / 2,201. | survey | Target: slice ≤ 800 lines, review trigger at 1,000. Not a gate. |
| Tree = `<game>_core/` + `<game>_3ds/` + `<game>_pc|linux/`. | all three | Turok's `src/PR/tengine/` + `port/` predates this. Do **not** re-root now (it would break every in-flight branch). Optional last brief S5 only retires the misnamed `port/fast3d/`. |
| Basenames are unique across trees. | `forsaken/CLAUDE.md:115-118` | Already true in `port/`; keep it when adding slices (prefix by directory, e.g. `c3d/04_texture.inc` vs `gl/04_resources.inc` is fine because the directory differs and they are never compiled alone). |

### 1.2 Comments

| Rule | Sibling evidence |
|---|---|
| A comment says what the code does and why, in the present tense. | all three |
| No iteration numbers, no stars, no "was / used to / fixed / the old code". | `iter N`: 0 in all three; `★`: 1 in 141k lines of forsaken, 0 elsewhere. Turok `port/`: 1,344 markers. |
| Dates only in structured pins: `/* @vfp-exempt R<id> — <reason>. measured <cost>. Verified YYYY-MM-DD. */` or a one-line `MEASURED <date>, <console>: <number>`. | t2k: 97 of 150 dates are pins; forsaken 11 of 14 |
| Name the symbol or the constant, never `file.c:1234` and never a value the code already states. | t2k `PRISTINE-SPEC.md` §2.3–2.4 ("grep the constant… prefer naming the constant") |
| Never cite a deleted file. | Turok has 236 references to `gfx_pc` / `gfx_cc.cpp` **[verified]**, both deleted. |
| History lives in the vault. If the history matters to a reader, end the comment with `(vault: turok/findings/<note-name>)`. | Turok `CLAUDE.md` "durable findings belong in `docs/gbi-free/` and Obsidian, not here" |
| Pins are comments that must survive cleanup. | t2k `PRISTINE-SPEC.md` §0.4 "that count must never drop" |

Style: `/* */` in C, `//` allowed in `.cpp`. Line length ≤ 110 (47 lines in `port/` exceed 160 today).

### 1.3 Configuration and switches

| Rule | Sibling evidence | Turok application |
|---|---|---|
| Debug settings are not in the player's file. | forsaken: `configs/debug.txt`, gitignored, used only by `DEBUG_ON` builds | Player keys in `turok.cfg`; developer keys in `turok.dev.cfg`, which the game reads and **never writes** (§3.3). |
| `getenv` is PC-only and rare. | 1 / 7 / 9 sites; 0 on 3DS in all three | One table in `port/src/turok_env.c`, read once at start. No `getenv` in `src/PR/tengine/`. |
| Harness and profiling hooks do not live on the main branch. | `forsaken/CLAUDE.md:188-192`; `mdk-sdl/AGENTS.md:55-57` | Deviation, documented: Turok keeps the `turok_hwinstr.h` call-site macros on master because they compile to nothing without `TUROK_HW_HARNESS`; the definitions stay in the harness overlay. Everything else diagnostic must be compiled out or gated by a dev key, and must sit in a `*_diag.inc` / `90_selftest.inc` slice. |

Note: none of the siblings filters its settings writer (all three rewrite the whole file). Saving only
player keys is a Turok decision, taken because Turok is the only one with 40+ diagnostic keys.

### 1.4 Gates and proof

| Rule | Sibling evidence |
|---|---|
| One front door runs every gate. | `forsaken/tools/perf/check.sh`, `mdk-sdl/tools/check.sh`, `t2k/tools/check.sh` |
| "No behaviour change" means object-identical, not "looks the same". | `forsaken/tools/verify_identical.sh` (compares instructions, relocations and non-debug data per object, with `-D__LINE__=0` and `-fmacro-prefix-map`) |
| Every gate has a control that proves it can fail. | `t2k/docs/PRISTINE-SPEC.md` §2.2 |
| One change per commit; the proof goes in the commit message. | `forsaken/CLAUDE.md` "Code conventions"; Turok `PERF_O3DS_60FPS_PLAN.md` §0.3 |

### 1.5 Docs and repo

- Root holds `README.md`, `AGENTS.md` (→ `CLAUDE.md`), `LICENSE`, Makefiles. Everything else under `docs/`,
  UPPER_SNAKE names (forsaken, mdk). `GBI_FREE_SPEC.md` belongs in `docs/`.
- New conventions go in a **new** file `docs/CODE_CONVENTIONS.md`. Do not edit `CLAUDE.md` / `AGENTS.md`:
  the owner has an uncommitted rewrite of both in the main tree.
- `.gitignore` covers `build*/` (siblings: `build/`, `build-*/`). Turok ignores only `build_3ds/` and
  `build_port/`; seven `build_3ds_*` directories show as untracked in the main tree.

---

## 2. Shared gates (briefs cite these by name)

Every implementer works in **its own worktree on its own branch off `perf/o3ds-60fps`**, never in
`/tmp/kilo/wt_perf`, never in `/mnt/nas/Development/turok`, never contacts the console.

**SETUP**
```sh
cd <your worktree>
ln -sf /mnt/nas/Development/turok/baserom.us.v12.z64 .
ln -sf /mnt/nas/Development/turok/src/PR/cartdata.dat src/PR/cartdata.dat
# base = the parent commit, built the same way, in a second worktree
TUROK_OUT=/tmp/tbx_base   GFX=egl tools/build_port.sh release     # in the base worktree
TUROK_OUT=/tmp/tbx_<ID>   GFX=egl tools/build_port.sh release     # in yours
```

**GATE-HOST** (every brief)
```sh
tools/gbi_census.sh | tail -1                        # must be CLEAN
make -f Makefile.3ds BUILD=build_3ds_<ID>            # your worktree only
NM=/opt/devkitpro/devkitARM/bin/arm-none-eabi-nm tools/check_no_fast3d.sh build_3ds_<ID>/turok.elf   # PASS
```

**GATE-ID** (pixel and state identity on the host)
```sh
tools/golden_capture.sh --no-build --bin /tmp/tbx_base/turok --out /tmp/caps_base
tools/golden_capture.sh --no-build --bin /tmp/tbx_<ID>/turok --out /tmp/caps_<ID>
for f in /tmp/caps_base/*.png; do cmp "$f" /tmp/caps_<ID>/$(basename "$f") || echo "DIFF $f"; done
diff <(grep '^| ' /tmp/caps_base/MANIFEST.md) <(grep '^| ' /tmp/caps_<ID>/MANIFEST.md)   # pixel-sha256 column
tools/dettick_ab.sh /tmp/tbx_base/turok /tmp/tbx_<ID>/turok                              # "dettick: IDENTICAL"
```
All 16 scenes must be byte-identical. This is base-vs-change identity; the open `title`/`fx6000` parity
regression against the committed goldens is pre-existing and not this track's to fix.

**GATE-SYM** (deletion proof on the 3DS ELF)
```sh
NM=/opt/devkitpro/devkitARM/bin/arm-none-eabi-nm
diff <($NM --defined-only build_3ds_base/turok.elf | awk '{print $3}' | sort -u) \
     <($NM --defined-only build_3ds_<ID>/turok.elf  | awk '{print $3}' | sort -u)
```
Only `<` lines, and exactly the symbols the brief lists. Any `>` line is a finding. Paste the diff and
`arm-none-eabi-size` of both ELFs into the commit message.

**GATE-OBJ** (after brief G0 exists): `tools/verify_identical.sh <base-ref>` reports IDENTICAL for every
object in the host and 3DS configurations. Required for comment-only and split commits.

**GATE-3DS**: `tools/ralph_emu_check.sh` last line `BOOT_OK`.

**GATE-APPLIANCE** (the coordinator runs it; the brief says when). Method of
`PERF_O3DS_60FPS_PLAN.md` §0.5: timedemo, fps 0, tick 0, realstep 0, fakeinput 7, stereo on, harness
logging to RAM, warp 2000 paired frames and warp 3000 per-draw fits; standing-camera `capture_frame 600`
A/B, AE 0, on warps 0 / 2000 / 6000. Accept when the paired cpu delta is within ±0.10 ms of the base taken
the same day. Worse than +0.10 ms: hold the commit and look at layout first (text size, and the address
mod 32 of `replayRange`, `tgfx_c3d_apply_native_draw`, `c3d_native_stage_mat`, `tgfx_draw_mesh_mvp`,
`native_queue_impl`, `turok_native_stage_impl`), because the ledger's lesson is that code layout alone
moved timings by about 0.1 ms (items 17 and 21).

**Log formats are an interface.** Do not change the text of `[hwtime]`, `[c3d] replay f=`, `MEM frame=`
or `[heap]` lines without telling the coordinator; the harness parses them. When a deleted subsystem fed
a field, keep the field and print 0 until the coordinator agrees to drop it.

---

## 3. Step 1 — cfg keys and env switches

### 3.1 cfg keys: full classification

`port/src/config.c` at `6a76401`: 60 numeric keys in the `strcmp(key, …)` chain (:625–:684), plus the
string keys `native`, `forcetint`, `bind_*`, `pad_*`. `turokConfigSave` (:716–:806) has 66 `fprintf`
lines. `amix_selftest` is parsed but not saved; `forcetint` is parsed but not saved; everything else
round-trips. On 3DS the file is created with all of it on first boot (`turok_main.c` :307–:317).

Reader counts are non-`extern` references outside `config.c` **[verified by grep]**.

**P = player setting (keep, document, save)** — 18 keys + binds

| key | default | readers | note |
|---|---|---|---|
| `mouse_sensitivity`, `mouse_invert` | 6.0, 0 | `gfx_sdl2.cpp` | PC |
| `walk_default` | 0 | seeds `g_turok_walk_mode` in `config.c` | |
| `window_width`, `window_height`, `fullscreen` | 1600, 900, 0 | `gfx_sdl2.cpp`, `options.c` | PC |
| `gamepad` | 1 | `gfx_sdl2.cpp` | PC |
| `swap_sticks`, `recenter_look`, `invert_look` | 0, 1, 1 | `input_3ds.c`, `tmove.c`, `options.c` | 3DS |
| `music` | 1 | `audio.c` | |
| `stereo_strength`, `stereo_swap`, `bottom_backlight` | 3.0, 0, 0 | `gfx_citro3d.cpp`, `gfx_3ds.c`, `options.c` | 3DS |
| `fog`, `drawdist`, `widescreen`, `nearclip` | 1, 1.0, 1, 4.0 | `tengine.c`, `camera.c`, `scene.c`, … | `nearclip` is the wall-clip fix; keep hand-editable |
| `bind_*` (13 actions × 2), `pad_*` | stock | `gfx_sdl2.cpp`, `input_3ds.c`, `options.c` | |

**A = advanced / owner decision** — keep readable; whether they are saved is the owner's call

| key | default | why it is not simply P or D |
|---|---|---|
| `fps`, `tick`, `realstep` | −1 (platform default) | The perf track exists to make `fps 60` + `tick 30` shippable. Until the owner decides whether that is a default or a menu option, treat as dev keys; promote to P when 60 fps ships. |
| `audio_3ds` | 1 | Only ever 0 for a firmware-less emulator. Dev key. |
| `stereo_z`, `stereo_w` | −1 (compiled default) | On-device tuning terms; the menu exposes `stereo_strength` only. Dev keys unless the owner wants them hand-editable. |

**D = live diagnostic (keep, never saved, read from `turok.dev.cfg`)**

| key | used by | evidence |
|---|---|---|
| `debug` | boot.log gate, 58 read sites | `sys_3ds.c` `plat3dsBootLog` |
| `warp`, `fakeinput`, `capture_frame` | coordinator timedemo and pixel A/B | `PERF_O3DS_60FPS_PLAN.md` §0.5 |
| `diagperf` | present-interval logger for retail consoles | commit `83bc9cd` |
| `memlog` | MEM heartbeat (`sys_3ds.c`, `gfx_citro3d.cpp`) | commit `02ab6ea` |
| `renderstub` | render-cost A/B | vault `3ds-render-stub-prof-instrument` |
| `forcemap`, `forcetint` | the only way to stage the map / tint scenes on 3DS | vault `s11-the-fakeinput-map-scene-never-stages-the-map`, `3ds7e-…` |
| `linstress` | two-thread linear-heap churn test at boot | vault `3ds5b-linear-heap-lock-belongs-to-the-allocator` |
| `nocensus` | mutes the census | dies with the census (brief D5) |

**X = audio keys, deferred to perf item 32 (AUDIO-HW)**: `synth_unlock_mix` (default 1 is the fix; commit
`acac009`, vault `synth-lock-scope-was-the-3ds-frame-time-bottleneck`), `audio_prof`, `audio_core1_pct`,
`amix_selftest`. Item 32 rewrites the audio path and owns these. This track only stops saving them.

**R = retired experiment (delete key and the non-default arm)**

| key | default | introduced | verdict that settled it (vault `10-projects/turok/findings/`) | consumer |
|---|---|---|---|---|
| `natcull` | 0 | `46c2698` iter 132 | `3ds6-the-cull-divergence-is-real-and-not-the-residual` | `c3d_plan_build` |
| `nativemip` | 0 | `90a19cc` iter 135 | `3ds6-the-mip-chain-is-not-the-bands-owner-and-the-residual-is-a-value-difference` | `c3d_tex_upload` |
| `nativefog` | −1 | `800614f` iter 139 | `3ds6-the-fog-stage-is-required-in-every-region-and-the-interior-is-native-after-all` | `c3d_native_stage_mat` |
| `nativefogpre` | 0 | `97e3d4f` iter 140 | `3ds6-the-fog-placement-is-not-the-residuals-owner` | `c3d_native_stage_mat` |
| `nativestagepass` | 0 | `8ae73f1` iter 143 | `3ds6-no-single-stage-owns-the-band-and-unit-1-is-unbound-but-unused` | `c3d_mat_apply` |
| `nativeshade` | 0 | `5d3bd4a` iter 152 | `3ds6-the-shade-lane-is-not-the-ac-owner-and-the-default-arm-stays-byte-identical` | `c3d_native_upload` + shader bool |
| `nativefogscale` | 100 | `3151d39` iter 153 | `3ds6-the-fog-scalar-family-is-worth-one-percent-and-the-per-pixel-fit-is-overfit` | `c3d_native_upload` |
| `nativefogwinv` | 0 | `628c79b` iter 165 | `gbi-free-3ds6-behind-camera-fog-rule-refuted`; superseded by commit `93e9f57` "behind-camera vertices carry the near-plane fog factor" | `c3d_native_upload` + shader bool |
| `nativeuvbias` | 0 | `9c3fac6` iter 167 | `3ds6-the-half-texel-convention-is-at-its-optimum-and-a-position-shift-cannot-raise-variance` | `tgfx_c3d_apply_native_draw` |
| `nativeshadeprev`, `nativeaprimshade` | 0 | `9427414` iter 169 | `3ds6-both-register-source-lanes-are-refuted-so-the-residual-is-the-texel-value` | `c3d_plan_stage` |
| `nativefogref` | 0 | `1abb76a` iter 173 | `3ds6-the-reference-fog-lane-can-be-mirrored-and-it-moves-no-pixel` | `c3d_plan_build` |
| `natfog` | 0 | `ca3b6bc` | `blend-derived-fog-gate-and-trilerp-collapse`; modes 1 and 2 are described in `config.c` itself as "legacy" and "unstable on 3DS" | `c3d_mat_wants_fog` |
| `nativedrawprobe` | 0 | `12615cc` iter 114 | bring-up probes for 3DS-3 … 3DS-6; the questions are closed (`3ds3b-…`, `3ds6-the-tev-chain-is-what-erases-the-world`, `3ds6-the-write-mask-and-the-inverted-compare`) | brief D6 |
| `linlock` | 1 | `b544651` iter 118 | `3ds5b-linear-heap-lock-belongs-to-the-allocator`: 0 is a known heap-corruption arm | `linheap_3ds.c` |
| `bake` | 0 | `37dbf8d` | reader sets `sAutoBake`, consumed only by unreachable Fast3D code (brief D2) | `gfx_citro3d_init` |
| `native` (+ env `TUROK_NATIVE`) | build default ALL | iter 104–323 | `p5-the-native-only-build-renders-itself-the-mask-must-be-a-build-default`; with the interpreter deleted a cleared bit has no fallback renderer | brief A6 |

The implementer reads the cited note before deleting each lever. If a note does not state the verdict the
table claims, the lever stays and the brief reports it. **[the mapping key → note is inferred from note
titles and the introducing commit; the notes were not all read in full]**

**Z = dead (no reader at all)** **[verified]**

| key | proof |
|---|---|
| `mpflip` | `grep -rnw g_cfg_mpflip port src/PR/tengine` hits only `config.c`. Introduced by `fc97dab` as a "TEMPORARY gray-world A/B". |
| `nativepoint` | same grep, only `config.c`. Superseded by commit `9304f50` "assert the per-draw point/linear sampler from the material flag". |
| `fogclamp` | one reader, `buildTev` in `gfx_citro3d.cpp`, which is reachable only from `gfx_citro3d_create_and_load_new_shader`, an uncalled vtable slot. |

**O = owner decision (dormant feature, not an experiment)**: `bake_textures`, `bake_mesh`, `bake_swz`
(Phase 5b offline bake; default 0; needs bake files on the SD card; `tgfx_texbake.c` 566 lines,
`tgfx_meshbake.c` 234, `tools/bake_*` ≈ 1,550 lines, 10 `TUROK_BAKE_*` env vars). The texture-warming
verdict ("works, buys nothing, keep off") is about M2b warming, not this bake, so it is not proof.
Default action: keep the code, move the three keys to dev keys.

### 3.2 env switches: full classification

191 `getenv(` sites, 133 distinct names **[verified]**. "tool" = set by a tracked script (comment-only
mentions do not count).

**Keep — runtime paths and platform (12, plus 2 system names)**: `TUROK_ROM`, `TUROK_CARTDATA`, `TUROK_CFG`, `TUROK_SAVE`,
`TUROK_PAK`, `TUROK_WIN_W`, `TUROK_WIN_H`, `TUROK_FPS`, `TUROK_TICK_FPS`, `TUROK_NOAUDIO`,
`TUROK_EGL_SURFACELESS`, `TUROK_DRI_NODE`, plus `DISPLAY` / `SDL_VIDEODRIVER` (not ours).

**Keep — harness, set by a tracked tool (17)**

| env | tool |
|---|---|
| `TUROK_MAX_FRAMES`, `TUROK_CAPTURE_FRAME`, `TUROK_CAPTURE_PATH` | `golden_capture.sh`, `dettick_ab.sh`, `bake_gate.sh` |
| `TUROK_WARP`, `TUROK_HUD`, `TUROK_FAKEINPUT` | `golden_capture.sh`, `play_level.sh` |
| `TUROK_QA_YAW`, `TUROK_QA_PITCH`, `TUROK_QA_SUN`, `TUROK_QA_TINT`, `TUROK_FXFORCE` | `golden_capture.sh` scene table |
| `TUROK_TICK_DIV`, `TUROK_STATEHASH` | `dettick_ab.sh` |
| `TUROK_CAPTURE_DEPTH` | `depth_diff.py` |
| `TUROK_WATCHDOG`, `TUROK_CRASHLOG`, `TUROK_FXLEAK` | `play_level.sh` |

**Keep — live host diagnostics, grouped in one table, documented in `docs/DIAGNOSTICS.md` (26)**.
These are the instruments for the open `title`/`fx6000` parity regression and for crash work:
`TUROK_NATIVE_WATCH` (+ `_FRAME`, `_SIZE`, `_ALL`), `TUROK_NATIVE_MESHLOG` (+ `_FRAME`),
`TUROK_NATIVE_IDBUF`, `TUROK_NATIVE_FXTINT` (the dynamic-draw twin of the id buffer), `TUROK_NATIVE_DYNLOG`, `TUROK_NATIVE_DYNFRAME`, `TUROK_NATIVE_ONLYMESH`,
`TUROK_NATIVE_SKIPMESH`, `TUROK_NATIVE_RANGE`, `TUROK_STATETRACE` (+ `_MAXLINES`), `TUROK_TEX_CENSUS`,
`TUROK_MAT_CENSUS`, `TUROK_GLDBG`, `TUROK_MODELOG`, `TUROK_FRONTENDLOG`, `TUROK_CRASHTEST`,
`TUROK_AUDIO_WAV`. The four self-tests (`TUROK_NATIVE_CLIPTEST`, `_FRAMETEST`, `_OWNERTEST`,
`TUROK_AMIX_SELFTEST`) fold into one `TUROK_SELFTEST=clip,frame,owner,amix`.

**Retire — superseded by a cfg key (3)**: `TUROK_MOUSE_SENS`, `TUROK_MOUSE_INVERT`, `TUROK_GAMEPAD`.

**Retire — the reference arm is gone (13)**

| env | proof |
|---|---|
| `TUROK_GBI_FOGVIS`, `TUROK_GBI_TEXCEN`, `TUROK_GBI_WATCH`, `_WATCH_FRAME`, `_WATCH_SIZE` | all inside uncalled vtable functions of `gfx_opengl.cpp` (`create_and_load_new_shader`, `upload_texture`, `gbiwatch`) **[verified]** |
| `TUROK_GBI_NOMIP` | calls `gfx_set_mipmap_filter`, which is `{ (void) mode; }` in `tgfx_frame.c` **[verified]** |
| `TUROK_NATIVE` | constant ALL, see `native` above |
| `TUROK_NATIVE_FRAMEOWN` | `tgfx_frame_owned()` default is `TUROK_GBI_DL ? 0 : 1` and the flag is pinned 0 |
| `TUROK_PAUSEBAR_GBI`, `TUROK_NATIVE_FONT`, `TUROK_NATIVE_BLOCK`, `TUROK_NATIVE_HUDPOINT`, `TUROK_NATIVE_FXOLD` | each selects a GBI-emit arm or an "old" arm; vault `p5-the-bar-is-staged-and-the-gbi-2d-layer-is-complete`, `s10-blue-is-a-shift-not-a-byte-point-is-now-default` **[inferred; confirm per site]** |

**Retire — settled host A/B levers in `tgfx_gl.c` (14)**: keep the default arm, delete the other.

| env | default arm to keep | vault note |
|---|---|---|
| `TUROK_NATIVE_QUANT` | 4 | `p1-map-residual-refuted-shade-and-lit-flag-uv-quant-now-default-on` |
| `TUROK_NATIVE_UVBIAS` | on | `half-texel-uv-centre-offset` |
| `TUROK_NATIVE_PREPROJ` | on | `p1-depth-parity-preprojection` |
| `TUROK_NATIVE_NEARCLIP` | on | `pd-revision-3-native-near-clip` |
| `TUROK_NATIVE_MAGFILTER`, `_MINFILTER_OFF`, `_MIPBIAS` | unset | `p1-map-residual-sampler-levers-were-create-time-and-the-minified-alpha-is-the-difference`, `native-texture-lod-parity` |
| `TUROK_NATIVE_SHADEGAIN`, `_LITOVERRIDE`, `_EDGEREF` | unset | `per-vertex-quantization-parity-refuted`, `tex-edge-rule-corrected` |
| `TUROK_NATIVE_FOGGATE`, `TUROK_TGFX_NOFOG`, `_FOGVIS`, `_FOGSCALE` | unset | `blend-derived-fog-gate-and-trilerp-collapse`, `p1-fog-term-matches-and-the-prop-parity-pixel-is-retracted` |

**Retire — one-investigation logs and test hooks with no tool (36)**: `TUROK_BARLOG`,
`TUROK_BARALPHA`, `TUROK_PAUSEBARLOG`, `TUROK_NATIVE_ALPHALOG`, `_BOXLOG`, `_MESHTRACE`, `_FRAMELOG`,
`_INDEXLOG`, `_DBG`, `_NEARLOG`, `_RESLOG`, `_FXLOG`, `_HUDLOG`, `_TEXDUMP`, `_MULTIPARTLOG`,
`_SHADOWLOG`, `_SKYLOG`, `_STAGELOG`, `_SUNLOG`, `_SUNTEST`, `_MORPHFIX`, `_NODCLEAR`, `TUROK_REGENLOG`,
`TUROK_REGENSTATE`, `TUROK_KILLALL`, `TUROK_FORCERUN`, `TUROK_FORCEOPTIONS`, `TUROK_QUICKSAVE_FRAME`,
`TUROK_QUICKLOAD_FRAME`, `TUROK_AUDIO_DUMP`, `TUROK_AUDIO_QUEUE`, `TUROK_AUDIO_TESTTONE`,
`TUROK_AUDIO_THREAD`, `TUROK_AUDIOLOG`, `TUROK_SEQLOG`, `TUROK_MUSIC` (duplicate of the `music` key).
**[group classification is inferred: "no tracked tool sets it" is verified, "nobody needs it" is not. The
coordinator strikes any name it still uses before brief A5 starts. `TUROK_NATIVE_MORPHFIX` and
`_NODCLEAR` change behaviour, not logging: keep the default arm.]** Audio names wait for item 32.

**Owner decision — Phase 5b bake (10)**: `TUROK_BAKE_DUMP`, `_DUMP_RAW`, `_LOG`, `_MESH`, `_MESH_DUMP`,
`_MESHPFX`, `_SWZ`, `_SWZPFX`, `_TEXTEX`, `_TEXTURES`. **Done (§10.1 item 2, branch `cleanup/retire-bake`):**
eight are deleted with the bake; `_DUMP` / `_DUMP_RAW` were kept but renamed `TUROK_TEXDUMP` /
`TUROK_TEXDUMP_RAW`, because `tools/tex_census.py` and the HD manifest key (`turokNativeTexKey`) use them.

**Dead on the tool side (set, never read)** **[verified]**: `TUROK_GFX_DUMP` (`run_turok.sh`,
`buildrun.sh`), `TUROK_VTXBAD` (`play_level.sh`).

### 3.3 Proposed player-facing `turok.cfg`

```
# Turok settings. Edit by hand or in the options menu.
mouse_sensitivity 6.00
mouse_invert 0
walk_default 0
window_width 1600
window_height 900
fullscreen 0
gamepad 1
swap_sticks 0
recenter_look 1
invert_look 1
music 1
stereo_strength 3.0000
stereo_swap 0
bottom_backlight 0
fog 1
drawdist 1.0000
widescreen 1
nearclip 4.0000
# input bindings (PC): key:<sdl name>, mouse1..5, wheelup/wheeldown, none
bind_forward key:w
…
# gamepad binds: a b x y l r zl zr start select dup ddown dleft dright none
pad_fire zr
…
```
The 3DS writer omits the PC-only rows and the PC writer omits the 3DS-only rows.

**Where diagnostics live**

- File `turok.dev.cfg` (PC: `$TUROK_DEVCFG` or `./turok.dev.cfg`; 3DS: `sdmc:/3ds/turok/turok.dev.cfg`).
  Same `key value` grammar. Read after `turok.cfg`. Never written by the game. Absent on a player's card.
- One table in `config.c`: `{ name, type, pointer, default, class }` with class `PLAYER` or `DEV`. The
  writer iterates `PLAYER` rows only. This replaces the 60-branch `strcmp` chain and the 66 `fprintf`s.
- Transition rule: a `DEV` key found in `turok.cfg` is still honoured for one release and logged once
  (`[config] dev key 'warp' in turok.cfg: move it to turok.dev.cfg`). It is not written back. The
  coordinator's harness scripts move their keys to `turok.dev.cfg` in the same window.
- A retired key in either file is ignored and logged once, so an old card does not break.
- Env: `port/src/turok_env.c` + `port/include/turok_env.h`, one table read at start-up, accessor
  `turokEnv(TUROK_ENV_<NAME>)`. Game code under `src/PR/tengine/` calls the accessor and never `getenv`.
  On 3DS the table is all-defaults (there is no environment).
- `docs/CONFIG.md` (player keys) and `docs/DIAGNOSTICS.md` (dev keys and env) are generated from the two
  tables by `tools/pristine_census.sh --docs`, so the docs cannot drift.

---

## 4. Step 2 — dormant paths

### 4.1 How "unreachable" was established

A source-level call graph over `port/` + `src/PR/tengine/` + `turoksnd/abi/` (appendix B). Roots: `main`,
every identifier in a macro body or static initialiser, and — the one deliberate restriction — only the
**9 called slots** of the two `GfxRenderingAPI` tables: `init`, `update_framebuffer_parameters`,
`start_frame`, `start_draw_to_framebuffer`, `clear_framebuffer`, `end_frame`, `finish_render`,
`internal_res_bind`, `internal_res_present`. `grep -rnE 's_rapi->|rapi->'` shows the only caller of the
table is `tgfx_frame.c` **[verified]**. The graph is conservative for everything else (a reference in any
`#if` arm counts), so it under-reports. Each brief re-proves its own list with GATE-SYM.

### 4.2 `gfx_citro3d.cpp` — the Fast3D record half (brief D2)

Unreachable function bodies, 1,728 lines **[verified]**. Largest:

| function | lines | what it was |
|---|---|---|
| `gfx_citro3d_draw_triangles` (+ `batchVaries`, `emitLeafTri`, `emitTessTri`) | 629 + 50 | Fast3D clip-space triangle recorder, UV tessellation |
| `gfx_citro3d_upload_texture` | 252 | N64 texture → PICA upload with facade bake |
| `bakeGetOrCreate`, `bakeBuildSlot`, `bakeWorkerMain`, `bakeThreadStart`, `bakeAllocSlot`, registry | ≈ 300 | Perfect Dark facade-bake worker thread |
| `buildStage`, `buildTevChain`, `buildTev`, `tevSrc`, `tevOpRgb`, `tevOpA`, `recConst` | ≈ 210 | combiner → TEV for `ShaderProgram` |
| `gfx_citro3d_create_and_load_new_shader`, `lookup_shader`, `load_shader`, … | ≈ 70 | shader cache (`<unordered_map>`, the only reason the file is C++) |
| `pdFacade*` | ≈ 70 | PD prop-facade registration |
| `gfx_citro3d_copy_framebuffer`, `select_texture_fb`, `create_framebuffer`, setters | ≈ 110 | Fast3D state setters |
| `bkPortFbSnap` | 44 | Banjo-Kazooie CPU framebuffer snapshot |

Compiled-out blocks in the same file **[verified: neither macro is defined anywhere]**:
`#if PD_DEBUG3DS` 31 blocks / 258 lines; `#ifdef BK_TRACE` 6 blocks / 170 lines (and
`port/include/turok_trace.h`, 86 lines, whose `BK_TR` expands to nothing).

Unconditional and **live today**: `gfx_citro3d_init` opens six files that belong to other games on every
boot — `sdmc:/3ds/perfectdark/{fog,texlodmips,mips,autobake}.txt` and
`sdmc:/3ds/banjo/{mips,mipnearest}.txt` (:3762–:3784). If a player has Perfect Dark's tuning files on the
card, Turok reads them. They only set variables that the dead code consumes, so removing them changes no
rendering.

Risk: low for behaviour (nothing reachable is removed), medium for timing (the link layout of every later
function in the object moves). Verification: GATE-HOST, GATE-SYM, GATE-3DS, GATE-APPLIANCE.

### 4.3 `gfx_citro3d.cpp` — the Fast3D replay half and the framebuffer route (brief D3)

These are branches inside live functions, so the call graph cannot see them. Proof is by writers:
`sCmds[sCmdCount++]` has exactly these writers **[verified]** —

| writer | sets | reachable |
|---|---|---|
| `native_queue_impl` (:3156) | `natIdx != 0`, `memset` first | yes |
| `gfx_citro3d_native_requeue_world`, `_plan` (:3224, :3263) | copies of native cmds | only under `nativedrawprobe` |
| `gfx_citro3d_clear_framebuffer` (:4403) | `clearDepth` | yes |
| `gfx_citro3d_draw_triangles` (:2482) | `natIdx = 0`, `bottom`, `fbBind`, `is2d`, fog fields, `tex0/1`, `prg` | no |
| `gfx_citro3d_copy_framebuffer` (:4340) | `fbOp = 1` | no |

So in `replayRange` every cmd is either `clearDepth` or `natIdx != 0`, and the tail after the native block
(`applyCmdState`, the `sTexValid` skip, `cmd->is2d` handling) never runs. Consequences:

| dormant piece | lines | who set the switch |
|---|---|---|
| `applyCmdState` (:2818–:3016) and its dedup shadow, `cmdStateInvalidate` | ≈ 230 | no cmd reaches it |
| `fogLutGet`, `sCurFogOn`, the FogLut disarm blocks in `replayRange` | ≈ 60 | `sCurFogOn` is set only in `applyCmdState` |
| `renderEyeIndirect`, `fbBlit`, `fbTestEnsure`, `prevSceneEnsure`, `sGameFbTex`, `sPrevSceneTex`, `sFbTest`, blur/lens state | ≈ 170 | `gfx_framebuffers_enabled` is `false` in `tgfx_frame.c` and set to 0 again in `turok_gfx.c` :97; `sFbTest` is assigned only inside `#if PD_DEBUG3DS`; `fbOp` has no live writer. Vault: `gray-world-fbblit-indirect-path-renders-but-invalidation-stays-unproven` |
| `replayBottom` and `cmd->bottom` | ≈ 25 | `bottom` is set only in `draw_triangles`; see §10 item 1 |
| `DrawCmd` fields that only the Fast3D arm fills | struct 100 → ≈ 32 bytes | — |

`sCmds[16384]` is 1,638,400 bytes of `.bss` **[verified with `nm --size-sort`]**. With a 32-byte record it
is 524 KB. That is a change to a hot structure: it needs its own commit and GATE-APPLIANCE.

Risk: medium. `replayRange` is the per-eye submit loop. The fix for "a native draw must disown the FogLut"
becomes "nothing ever arms the FogLut", which is stronger, but the commit must still show device AE 0.
Trap-first option (recommended): one commit that logs once via `plat3dsBootLog` if a cmd with
`natIdx == 0 && !clearDepth` is ever replayed; the coordinator's run shows it silent; the next commit
deletes. This mirrors the perf track's "assert mode, then remove".

### 4.4 `tgfx_c3d.c` — census, owner, patch machinery (brief D5)

What: `c3d_census_draw`, `c3d_census_shade`, `c3d_patch_note`, `c3d_ref_zw`, `c3d_census_patch`,
`c3d_census_owner`, `c3d_owner_dump`, `c3d_census_patch_reset`, `c3d_census_frame_clear`,
`c3d_fogref_report`, `c3d_census_report`, their state (≈ :3184–:3330 and :4092–:4342) and the call sites
in `tgfx_c3d_native_frame_reset`, `c3d_native_stage_mat`, `tgfx_c3d_apply_native_draw` and
`tgfx_draw_mesh_mvp`. All gated by `g_cfg_debug && !g_cfg_nocensus`. ≈ 1,450 lines.

Why it is not needed:
- Its purpose was the 3DS-6 parity investigation between the native arm and the Fast3D "reference" arm
  (vault `3ds6-census-cadence-and-the-shade-lane`, `gbi-free-3ds6-handoff-the-parked-device-parity-residual`).
  The reference arm is deleted. `c3d_fogref_report` reads `gfx_citro3d_fog_population`, whose counters are
  incremented only in `gfx_citro3d_draw_triangles`, so it reports zeros **[verified]**.
- Every appliance run in the perf plan is taken with the census muted (§0.1 "census muted", commit
  `d4c7392` "nocensus pace mute"). `sys_3ds.c` records why: the census cost about 47 s of logging per frame.
- Perf item 22 already removed the parts that ran with debugging off.

Why it needs a sign-off anyway: it is an instrument, and the device parity residual is parked, not closed.
**The coordinator confirms before D5 runs.** Recovery is `git show pre-pristine:port/src/tgfx_c3d.c`.

Keep: `capture_frame` (pixel A/B), the `[c3d] replay` and `MEM` lines, the boot breadcrumbs, `g_turok_phase`,
every `HWI_*` / `HWF_*` macro.

Risk: low for behaviour (debug-gated), medium for timing (≈ 6 KB of text leaves the hot object; the two
`if (g_cfg_debug && !g_cfg_nocensus)` tests leave `tgfx_draw_mesh_mvp` and `tgfx_c3d_apply_native_draw`).

### 4.5 `tgfx_c3d.c` + `gfx_citro3d.cpp` — native draw probes (brief D6)

`nativedrawprobe` modes 1–12: `tgfx_c3d_probe_queue` (3,088 bytes of text), `c3d_probe_texture_queue`,
`c3d_probe_world_queue`, `c3d_probe_fog_queue`, `tgfx_c3d_flat_tev`, `_tex0_tev`, `_relax_cull`,
`_relax_depth`, `_depth_always`, `_depth_gequal`, `gfx_citro3d_native_requeue_world`, `_plan`,
`nativeProbeState`, `nativeProbeTexState`, the `NATF_PROBE_*` flags, and four `if (g_cfg_nativedrawprobe …)`
branches plus the `NATF_PROBE_*` tests **inside `replayRange`'s per-draw path**. ≈ 700 lines.
Set by: `turok.cfg nativedrawprobe`, default 0. Questions they answered are closed (table in §3.1).
Risk: medium (hot loop). GATE-APPLIANCE and device AE 0.

### 4.6 Static storage that only dormant routes use

From `arm-none-eabi-nm --size-sort build_3ds/turok.elf` **[verified]**; total `.bss` 18,990,292 bytes.

| symbol | bytes | status |
|---|---|---|
| `display_list_a`, `display_list_b` | 2 × 2,080,768 | `GLIST_LEN` was raised from 16,384 to 262,144 under `PLATFORM_PORT` (`defs.h` :41–:45) so Fast3D-era lists could not overflow. `tools/gbi_census.sh` asserts the game emits zero GBI commands, so nothing is written. Restoring 16,384 returns ≈ 3.9 MB. Brief D8. |
| `sCmds` | 1,638,400 | shrinks to ≈ 524 KB with the slim `DrawCmd` (brief D3) |
| `sTexPool`, `sTexSum`, `sTexBHash`, `sBakeHash`, `sTexFree`, `sBakeSrc`, `sTexSrcAddr`, `sTexScaleS/T`, … | ≈ 330,000 | Fast3D texture pool, gone with D2 |
| `fifo_buffer` | 65,536 | RDP FIFO; engine source, leave |
| `cfb_16_a/b/c` | 3 × 153,600 | N64 framebuffers; the legal screen is decompressed into `cfb_16_a` (`frontend.c`), leave |
| `MtxPool` | 524,288 | live (animation matrices feed the native transform walk), leave |

### 4.7 Host: `gfx_opengl.cpp` and `tgfx_gl.c` (briefs D1, A4a)

`gfx_opengl.cpp`: 1,093 lines of unreachable function bodies **[verified]** — `create_and_load_new_shader`
(434), `gbiwatch` (139), `shader_item_to_str` (64), `copy_framebuffer` (54), `set_depth_mode` (40),
`create_framebuffer` (34), `upload_texture` (30), the setters and getters. Live: `init`, `start_frame`,
`end_frame`, `finish_render`, `update_framebuffer_parameters`, `start_draw_to_framebuffer`,
`clear_framebuffer` (with the `TUROK_CAPTURE_DEPTH` dump), `internal_res_bind`, `internal_res_present`,
extension/debug setup. `gfx_framebuffers_enabled` branches collapse to the "disabled" arm.

`tgfx_gl.c`: no dead functions beyond unused HAL entries (below). Its dormant content is the 14 settled
levers of §3.2 and their helper functions (`quant_mask`, `shade_gain`, `native_edge_ref`,
`native_mag_point`, `native_min_off`, `native_mip_bias`, `lit_override`, `uv_bias_for`, fog levers in
`set_frame_uniforms`, `build_projected` / `build_clipped` alternates). ≈ 330 lines.

### 4.8 The interface that is left (brief D4)

- `struct GfxRenderingAPI` shrinks from 41 slots to the 9 called ones.
- HAL entries with no caller in either backend **[verified]**: `tgfx_draw_mesh`, `tgfx_draw_lines`,
  `tgfx_2d_quad`, `tgfx_dyn_alloc`, `tgfx_dyn_draw`, `tgfx_fullscreen_tint`, `tgfx_push_matrix`,
  `tgfx_pop_matrix`, `tgfx_mul_matrix`, `tgfx_mul_n64mtx`, `tgfx_set_lights`, `tgfx_set_eye`,
  `tgfx_begin_frame`, `tgfx_end_frame`, `tgfx_clear`, `tgfx_rt_create`, `tgfx_rt_bind`, `tgfx_rt_texture`,
  `tgfx_occlusion_visible`, `tgfx_note_pipeline_lost`, `tgfx_backend_name`, `tgfx_shutdown`,
  `turok_native_lit_cache_cleared`, `turok_native_state_owned`. `turok_gfx.h` is 829 lines, 58 % comment.
- `tgfx_frame.c`: the `g_gbiflush_*` probe globals (for the deleted `gbiwatch`), `gfx_run`,
  `gfx_set_framebuffer`, `gfx_copy_framebuffer`, `gfx_texture_cache_clear`, `gfx_texture_cache_delete`,
  `gfx_texture_cache_delete_range`, `gfx_set_mipmap_filter`, `gfx_destroy`,
  `gfx_get_current_rendering_api`.
- Files with no remaining purpose: `port/src/tgfx_cc_stub.cpp`, `port/fast3d/gfx_cc.h`,
  `port/fast3d/gfx_texcache.h` (one includer, `gfx_opengl.cpp`), `port/fast3d/gbi_ext.h` (no includer
  at all **[verified]**),
  `port/include/turok_trace.h`, `port/fast3d/shaders/gfx_citro3d.v.pica` stays (the depth-clear quad still
  uses the compatibility program).
- `tools/check_no_fast3d.sh`: the "12-function contract" lists `gfx_run`, `gfx_set_framebuffer`,
  `gfx_set_mipmap_filter`, `gfx_copy_framebuffer`, `gfx_texture_cache_clear`, `gfx_texture_cache_delete`,
  `reset_texture_state` (no definition exists anywhere). The linker already drops five of them:
  `nm build_3ds/turok.elf` has `gfx_init`, `gfx_start_frame`, `gfx_end_frame`, `gfx_set_mipmap_filter`,
  `gfx_texture_cache_delete`, `turok_gfx_scissor_rect`, `turok_gfx_viewport_rect` and none of the other
  five **[verified]**. After D4 the contract is `gfx_init`, `gfx_start_frame`, `gfx_end_frame`,
  `turok_gfx_scissor_rect`, `turok_gfx_viewport_rect`. Tightening the allow-list makes the gate stricter,
  which is the point. Keep the rasteriser pattern check and add a control run (an ELF with one extra
  `gfx_foo` symbol must fail).

### 4.9 The seam mask (brief A6)

`g_turok_native`, `TGFX_SEAM_S1..S14`, `tgfx_native_seam`, `tgfx_native_seam_supported`,
`tgfx_native_draw_supported`, `mask_parse`, `seam_from_token`, `tgfx_native_announce`, the `native` key
and `TUROK_NATIVE`. 46 test sites in 12 engine files plus `tgfx_common.c` :45–:178.
Proof it is constant: `tgfx_native_seam_supported` returns 1 for all 14 seams on 3DS (`tgfx_c3d.c` :3049)
and unconditionally on GL (`tgfx_gl.c` :1713); the mask defaults to ALL when no lever speaks
(`tgfx_native_init`); a cleared bit selects "the Fast3D gSPDisplayList", which does not exist.
The implementer first demonstrates the claim (`TUROK_NATIVE=0` produces a cleared frame on w0), then folds
every test to true. Risk: medium, because the edits are in engine files behind `PLATFORM_PORT`. GATE-ID
must be byte-identical; GATE-APPLIANCE because `geometry.c` and `textload.c` are per-section paths.

### 4.10 Boot self-tests (brief D7)

`tgfx_init` runs `tgfx_c3d_mat_selftest`, `_tex_selftest`, `_stereo_selftest`, `_hw_selftest` on every
boot of every player's console (≈ 3.9 KB of text, 262 lines). They are instruments (perf item 9's brief
cites `tgfx_c3d_mat_selftest` as proof), so they stay, but run only when `debug 1` or dev key `selftest 1`.
Risk: low; boot path only. Verify with GATE-3DS and one appliance boot.

### 4.11 Tools written for the deleted interpreter (brief T1, coordinator decides)

| tool | lines | status |
|---|---|---|
| `tools/gbi_census.sh`, `tools/check_no_fast3d.sh`, `tools/golden_capture.sh`, `tools/dettick_ab.sh`, `tools/build_port.sh`, `tools/ppm_ab.py`, `tools/ralph_emu_check.sh`, `tools/test_matreg.c` | — | required gates, keep |
| `tools/gbi_sites.py` | 66 | names a line that reintroduces a GBI command; companion of the census, keep |
| `tools/gb_emit_census.py` | 92 | "which opcodes at a given `TUROK_GBI_DL` value"; the flag is pinned, retire |
| `tools/cc_const_compare.py` | 479 | compares native TEV rules against the Fast3D rules in `gfx_citro3d.cpp`; dies with D2, retire |
| `tools/section_census.py` | 665 | Phase 0 opcode census; historical, retire or keep as ROM tooling |
| `tools/ppm_hfprobe.py`, `tools/ppm_scale_split.py` | 151, 260 | 3DS-6 residual analysis; retire with the census |
| `tools/check_gbi_flags.sh` | 47 | still meaningful while `gbi.h` constants are mirrored in `tgfx_common.c`, keep |
| `tools/depth_diff.py` | 127 | uses `TUROK_CAPTURE_DEPTH`, keep |
| `buildrun.sh`, `run_turok.sh` | 19, 13 | both `cd /mnt/nas/Development/turok` (the owner's main tree) and export the dead `TUROK_GFX_DUMP`; fold into `play_level.sh` or retire |
| `tools/gate-stats.sh`, `tools/install-hooks.sh` | 72, 18 | depend on `.githooks/` and `.claude/`, which are untracked in the main tree; owner |

---

## 5. Step 3 — comments

### 5.1 Inventory

| file | lines | comment lines | comment % | markers (lines) |
|---|---|---|---|---|
| `port/src/tgfx_c3d.c` | 6,556 | 2,515 | 38 | 449 |
| `port/fast3d/gfx_citro3d.cpp` | 4,603 | 1,537 | 33 | 158 |
| `port/src/tgfx_gl.c` | 3,119 | 828 | 26 | 74 |
| `port/include/turok_gfx.h` | 829 | 485 | 58 | 42 |
| `port/src/config.c` | 806 | 291 | 36 | 36 |
| `port/src/tgfx_common.c` | 1,786 | 528 | 29 | 35 |
| `port/fast3d/shaders/tgfx_native.v.pica` | — | — | — | 19 |
| `port/src/sys_3ds.c` | 442 | 182 | 41 | 17 |
| 14 other `port/` files | | | | 49 |
| `src/PR/tengine/` (port edits) — `onscrn.c` 52, `geometry.c` 31, `tengine.c` 17, `pause.c` 9, 21 more files | | | | 207 |

Marker regex: `iter [0-9]+|3DS-[0-9]|★|PD failure|GBI-free`. Occurrences in `port/`: 1,344 **[verified]**.
Related debt: 236 references to deleted `gfx_pc`/`gfx_cc.cpp`, 249 `file.c:NNN` references, 217
`CLAUDE.md` / `§N` references, 181 Perfect Dark / Banjo references, 292 uses of "Fast3D".

Most of this disappears with the deletions of step 2. Do the comment pass **after** a file's deletions and
split, so nobody rewrites comments on code that is about to go.

### 5.2 The standard

1. Present tense. What the code does and why it must be this way.
2. One fact per comment; the comment sits on the line or block it explains.
3. No history: no iteration numbers, phase tags, stars, dates, "was", "used to", "fixed", "the old code",
   measurement narratives, or names of people or sibling projects.
4. No `file:line`. Name the function or constant.
5. Units and conventions stay (matrix order, clip-space range, register bank ownership, thread ownership).
   Those are the comments a reader cannot reconstruct.
6. Hardware facts stay, stated as facts, with one structured evidence line when a number is involved:
   `MEASURED 2026-12-08, Old 3DS: 32 native draws send 520 bytes lazy vs 16,640 eager.`
7. If the history is what stops someone from repeating a mistake, end with `(vault: turok/findings/<note>)`.
8. `@vfp-exempt` pins and the `HWI_*`/`HWF_*` `// INSTR:` tags are never removed or reworded.
9. A function-header comment is ≤ 12 lines. Longer explanations belong in the vault note it links.

### 5.3 Before / after, from this tree

Before — `port/src/tgfx_c3d.c`, header of `c3d_native_mvp` (:2797–:2845; 49 lines, abridged here):

```c
 * `mp` is the interpreter's column-major MP_matrix (gfx_pc.cpp gfx_sp_vertex: out.x = mp[0]*x + …
 * ★★ 3DS-5(a) — THE NATIVE STAGE IS `tf x mp`, AND `tf` IS THE FRAME'S OWN PER-EYE TRANSFORM.
 * The Fast3D arm's vertex shader computes `out_i = dot(tf.r[i], c)` where `c = mp * v` is the GL clip
 * position gfx_pc already produced, and `tf` is buildTransform() (gfx_citro3d.cpp:2461) for THIS eye, …
 * ★ WHAT THE RE-DERIVED COPY COST (found here, not in the probe): this function used to hardcode
 *     out.x = G.row1, out.y = -G.row0, out.z = (G.row2 - G.row3) * 0.5, out.w = G.row3
 * — a snapshot of buildTransform(eyeSign 0, zoom 1) taken when the native path had no stereo. It had
 * DRIFTED on shear and warp zoom, …
 * ★★ 3DS-6 CORRECTION — THE DEPTH TERM IT ALSO DROPPED WAS NOT REDUNDANT, AND THAT COST THE WHOLE WORLD.
 * 3DS-5a removed `0.5*(row2-row3)` on the reasoning that gfx_pc already emits the FINAL pre-perspective
 * `z = (z_orig - w)/2` on the CPU for PLATFORM_3DS (gfx_pc.cpp:2132-2138) … the measured 3DS-6 residual
 * (mae 13.71 / bad_pct 51.09 %, 7396 colours collapsing to 485). …
```

After:

```c
/* Compose the per-draw vertex matrix: mvp = tf * G.
 *
 * mp is the game's model-projection matrix, column-major, in N64/GL clip space (y up, z in [-w, +w]).
 * G is mp read as rows. tf is this eye's panel transform from buildTransform(): panel rotation,
 * stereo shear and warp zoom.
 *
 * PICA clip z is [-w, 0], so row 2 of G is remapped to (z - w) / 2 before the multiply. The remap
 * must come first: tf's row 1 carries the stereo shear, which multiplies the remapped z. Remapping
 * after it would shear by the wrong depth and the two eyes would disagree.
 *
 * The matrix is built at replay, never at record time, because the same queued draw is replayed
 * once per eye with a different tf.
 * (vault: turok/findings/3ds5a-native-mvp-is-tf-times-mp-not-a-copy,
 *         turok/findings/3ds6-depth-remap-and-the-clip-census) */
```

49 lines become 14. Nothing a maintainer needs is lost; the two investigations are one click away.

### 5.4 Per-file procedure (preserves unique knowledge)

For each slice (or file), in one commit:

1. Load the vault tools: `ToolSearch "select:mcp__obsidian__search_notes,mcp__obsidian__read_note"`.
2. List the journal blocks: `grep -nE 'iter [0-9]+|3DS-[0-9]|★|PD failure|GBI-free|PD-revision|§[0-9]' <file>`.
3. For each block, write down the claims it makes (one line each).
4. For each claim, search the vault: `search_notes` with `pathPrefix: "10-projects/turok"`, query = the
   block's tag (`3DS-5a`, `iter 153`) or its key noun (`fog shadow`, `depth remap`). The vault already has
   about 370 Turok findings, most titled after exactly these tags. Also check
   `30-architecture/patterns/` and `docs/gbi-free/findings/` (71 tracked copies).
5. Three outcomes:
   - **In the vault**: rewrite the comment to the standard and link the note.
   - **Not in the vault and it is a durable fact** (a hardware behaviour, a measured number, a rule that
     prevents a regression): do not write to the vault yourself. Append it to
     `docs/PRISTINE_VAULT_QUEUE.md` as `file / symbol / the claim, verbatim / suggested note name`. The
     coordinator banks the queue. The comment keeps the fact until the queue entry is banked.
   - **Not in the vault and it is narrative** (what was tried, in which order): delete.
6. Prove nothing else changed: GATE-OBJ IDENTICAL. A comment commit that changes an object is rejected.
7. Run `tools/pristine_census.sh`; the file's marker count must be 0 and the budget file is ratcheted down.

Never write ROM bytes, asset data or secrets to the vault or to the queue.

---

## 6. Step 4 — split the giant files

### 6.1 Rules

- **Contiguous cuts in the current order.** With `-ffunction-sections` the linker places functions in the
  order the object presents them. A unity translation unit whose slices are included in the original
  order produces the same object, so the layout cannot move. Reordering functions (for example moving all
  self-tests into one slice) is a different kind of change: it goes in its own commit with GATE-APPLIANCE.
- One file per commit. The commit touches no line of code: it creates the slices, replaces the body of the
  host file with `#include` lines, and adds the slice headers. GATE-OBJ must report IDENTICAL.
- The host file keeps its name and path, so `Makefile.3ds`, `tools/build_port.sh`,
  `tools/check_no_fast3d.sh` and the shader-header dependency rule
  (`$(OBJDIR)/port/src/tgfx_c3d.c.o: …tgfx_native_shbin.h`) are untouched.
- Split after the deletions. Slices of dead code are wasted work, and a split rewrites every line, so any
  branch still in flight on that file cannot be rebased across it. Split a file only when no perf item
  owns it (§9).
- The I-cache finding: on the Old 3DS, layout or size changes in hot code moved timings by about 0.1 ms
  (ledger: items 17 and 21). The identical-object proof means the split itself cannot do that; one
  confirmatory GATE-APPLIANCE run after all four splits closes the question on hardware.

### 6.2 `port/src/tgfx_c3d.c` → `port/src/c3d/` (after D5, D6, A3; ≈ 4,400 lines before the comment pass)

| slice | current lines (locator) | responsibility | ≈ lines |
|---|---|---|---|
| `01_state.inc` | 1–255 | includes, externs, retained-span linear allocator, matrix scratch, shared types | 250 |
| `02_init.inc` | 256–426 | native shader load and uniform locations, `tgfx_init`, frame no-ops | 170 |
| `03_frame_state.inc` | 427–671 | clears, depth-clear apply, frame-clear apply, viewport/scissor, matrix loads, published fog/depth/cycle state | 245 |
| `04_texture.inc` | 672–1341 | texel decode and wrap, mip build, `c3d_tex_upload`, content hashes, texture registry, texture self-test | 670 |
| `05_mesh.inc` | 1344–1509 | mesh create/lookup/update/release, resource stats | 165 |
| `06_tev_plan.inc` | 1511–2264 | combiner classification, `C3dMatPlan`, stage planning, fog planning, `c3d_plan_build` | 700 |
| `07_material.inc` | 2371–2795 | dedup shadows and invalidation, constant folding, `c3d_mat_apply`, `tgfx_bind_material`, material and hardware self-tests | 420 |
| `08_uniforms.inc` | 2797–3070 | `c3d_native_mvp`, mono transform, `c3d_native_upload`, capability answers | 270 |
| `09_stage.inc` | 3071–3700 | per-draw fog alpha, `C3dNatMat` registry, frame reset, `c3d_native_stage_mat` | 560 |
| `10_apply.inc` | 3701–4091 | program ownership, texture-bind dedup, `tgfx_c3d_apply_native_draw` | 360 |
| `11_draw_mesh.inc` | 5223–5711 | `tgfx_draw_mesh_mvp`, `tgfx_c3d_apply_native_uv`, stereo self-test | 390 |
| `12_draw_dyn.inc` | 6094–6554 | light/look-at/aspect setters, line expansion, `c3d_dyn_submit`, `tgfx_draw_dyn_mvp`, 2-D quads, frame-clear bands | 430 |

Hot slices: `09`, `10`, `11`, `12`. After the comment pass the total is ≈ 3,500.

### 6.3 `port/fast3d/gfx_citro3d.cpp` → `port/fast3d/present/` (after D2, D3, D6; ≈ 1,300 lines)

| slice | responsibility | ≈ lines |
|---|---|---|
| `01_state.inc` | tunables, `DrawCmd`, `NatDraw`, streaming VBO, linear-heap vertex addressing, stereo parameters | 220 |
| `02_transform.inc` | `buildTransform`, stereo refresh, `applyViewport`, GPU command-segment sampling | 200 |
| `03_queue.inc` | `native_queue_impl`, `gfx_citro3d_native_queue`, retained-span queue entry | 120 |
| `04_replay.inc` | `bindCompatProgram`, `replayRange` (hot) | 200 |
| `05_frame.inc` | `setupPipeline`, `gfx_citro3d_init`, `start_frame`, `end_frame`, `finish_render`, target clear, depth-clear cmd, MEM heartbeat, the API table | 520 |

Renaming the host to something that does not say "citro3d Fast3D backend" is part of optional brief S5.

### 6.4 `port/src/tgfx_gl.c` → `port/src/gl/` (after A4a; ≈ 2,750 lines; the pilot)

| slice | current lines | responsibility | ≈ lines |
|---|---|---|---|
| `01_state.inc` | 1–260 | includes, GL object types, matrix helpers | 150 |
| `02_program.inc` | 262–597 | `compile`, `build_program` (GLSL source), `tgfx_init`, `tgfx_shutdown` | 335 |
| `03_frame_state.inc` | 600–975 | clears, viewport, frame clear, matrices, fog/depth state, published state | 375 |
| `04_resources.inc` | 976–1328 | lights, textures, meshes, resource stats | 350 |
| `05_material.inc` | 1330–1700 | render state, attributes, uniforms, `tgfx_bind_material` | 340 |
| `06_diag.inc` | 1701–2330 | host instruments: mesh log, id buffer, pixel watch, mesh select | 500 |
| `07_draw_mesh.inc` | 2331–2739 | near clip, pre-projection, `tgfx_draw_mesh_mvp` | 380 |
| `08_draw_dyn.inc` | 2740–3119 | dynamic log, line expansion, `tgfx_draw_dyn_mvp`, 2-D quads | 330 |

### 6.5 `port/src/tgfx_common.c` → `port/src/common/` (after A6 and perf item 19; ≈ 1,450 lines)

| slice | current lines | responsibility | ≈ lines |
|---|---|---|---|
| `01_clip.inc` | 1–370 | init, near-clip (`tgfx_clip_near_tri`, fan indices) and its self-test | 250 |
| `02_owner.inc` | 371–620 | resource ownership ledger and its self-test | 250 |
| `03_transform.inc` | 621–1040 | N64 matrix walk, lights, look-at capture | 400 |
| `04_drawstate.inc` | 1041–1210 | per-frame draw-state base, per-draw capture | 170 |
| `05_frame_clear.inc` | 1211–1400 | staging buffer, frame ownership, clear bands and self-test | 190 |
| `06_stage_replay.inc` | 1401–1786 | `turok_native_stage_impl`, dynamic staging, `tgfx_native_replay` (hot) | 330 |

`gfx_opengl.cpp` (≈ 520 lines after D1) and `config.c` (≈ 330) need no split.

---

## 7. Step 5 — repo clutter (list only; nothing was removed)

Snapshot 2026-12-08 13:12 MST. 46 worktrees, 32 local branches, 3 stashes, 32 untracked entries in the
main tree. `/tmp/kilo` holds 20 GB. **`/tmp` does not survive a reboot.**

### 7.0 Do this before removing anything

1. **Commit the harness overlay to a branch.** Eleven detached worktrees carry uncommitted harness changes
   (in the four that were diffed: 8 files, +611 to +635 lines: `Makefile.3ds`, `gfx_3ds.c`, `gfx_citro3d.cpp`, `audio_3ds.c`, `config.c`,
   `os_shim.c`, `sys_3ds.c`, `turok_main.c`). The header of `turok_hwinstr.h` says the hook definitions
   "live in the harness overlay's `port/src/sys_3ds.c`". A reboot or a `git worktree remove --force`
   loses the instrument every appliance number depends on. Copies also exist as diff files in the
   session scratchpad (`harness_overlay_v3.diff`, `instr2_harness.diff`, `item01_harness.diff`, …), which
   is not durable either. mdk-sdl keeps the equivalent on a branch, `harness/3ds-profiling`.
2. Tag the current tips: `git tag pre-pristine perf/o3ds-60fps`, and one tag per unmerged branch that the
   owner agrees to delete.
3. Never touch the main tree's modified tracked files: `AGENTS.md`, `CLAUDE.md`,
   `src/PR/tengine/control.c`, `src/PR/tengine/tmove.c`.

Protected, never delete: `master`, `hw-soak`, `exp/native-drawstate`, `upstream/legacy-port`, every remote
branch.

### 7.1 Worktrees

**Safe to remove** (clean, HEAD is on a branch, the work is merged or the worktree was a measurement copy)

| worktree | HEAD | why |
|---|---|---|
| `/tmp/kilo/wt_apw` | `465f0d9` `fix/audio-pool-warn` | merged into master |
| `/tmp/kilo/wt_arace` | `941f60d` `fix/audio-adpcm-race` | merged into master |
| `/tmp/kilo/wt_synth` | `6715f66` `exp/synth-core1` | merged into master |
| `/tmp/kilo/wt_presynth` | `5e10132` detached | commit is in master |
| `/tmp/kilo/wt_perf_sim` | `a544974` detached | commit is in master |
| `/tmp/kilo/wt_p01_base`, `wt_p02_base` | `8ed38b2`, `999a3f0` detached | base builds for items 1 and 2; commits are in `perf/o3ds-60fps` |
| `/tmp/kilo/wt_meas_td_i17`, `wt_meas_td_i17chk` | `46da64a` detached | measurement copies of rejected item 17; commit is on `perf/item17-small` |
| `/tmp/kilo/wt_p01`, `wt_p02`, `wt_p03`, `wt_p04`, `wt_p05`, `wt_p08`, `wt_p22` | item branches | merged into `perf/o3ds-60fps`; only untracked entry is `build_3ds_native/` |
| `/tmp/kilo/wt_merge` | `9729115` detached | commit is in master; only untracked entry is `turoksnd/turoksnd` |
| `/mnt/nas/Development/turok/.kilo/worktrees/guiltless-sidewalk` | `02d663c` detached | clean; commit is `feat/regional-rom-selection`, which is on origin and upstream |
| `/mnt/nas/Development/turok-clean` | `d0e680f` `chore/prune-vendored` | clean, merged, pushed. It lives on the NAS beside the main tree, so tell the owner before removing |

**Needs the coordinator** (in use, dirty, or the only home of a commit)

| worktree | state | note |
|---|---|---|
| `/tmp/kilo/wt_perf` | `perf/o3ds-60fps` | the active branch |
| `/tmp/kilo/wt_master` | `master` | integration |
| `/tmp/kilo/wt_soak` | `hw-soak`, 1 modified file (`gfx_citro3d.cpp`) | protected branch; uncommitted change |
| `/tmp/kilo/wt_instr2`, `wt_p09` | `perf/instr2`, `perf/item09-matsplit` | created during this survey; active |
| `/tmp/kilo/wt_ahw` | `feat/audio-hw` | item 32, active |
| `/tmp/kilo/wt_p10` | `perf/item10-replay` `50abfb2` | items 10 + 26, unmerged |
| `/tmp/kilo/wt_p13` | `perf/item13-nearestregion` | parked item, unmerged |
| `/tmp/kilo/wt_p17`, `wt_p18` | rejected items 17, 18 | clean; the branch is the only record of the rejected code |
| `/tmp/kilo/wt_p04h`, `wt_p10h`, `wt_p18h`, `wt_ovl17` | detached, 8 modified files each | harness overlay, uncommitted |
| `/tmp/kilo/wt_p01_h` | detached, 16 modified, 5 untracked | harness overlay + item-1 call sites, uncommitted |
| `/tmp/kilo/wt_hwperf`, `wt_hwsynth`, `wt_hwtest` | detached, 8 / 11 / 11 modified | harness variants, uncommitted; untracked `tools/hw_cycle.sh`, `hw_guard.sh`, `docs/gbi-free/HW_SOAK_HARNESS.md` |
| `/tmp/kilo/wt_bis_i21only`, `wt_bis_i23only`, `wt_comb` | detached at `18a9000`, `f1be8d5`, `eeffefc`; 8 modified each | **these commits are on no branch**; removing the worktree leaves them reachable only through the reflog |
| `/tmp/kilo/wt_capped` | detached at `665ad42`, 3 modified | uncommitted edits to `Makefile.3ds`, `gfx_3ds.c`, `config.c` |
| `/tmp/kilo/wt_perf_render` | detached, 2 modified (`tgfx_common.c`, `tgfx_gl.c`) | the render analyst's uncommitted edits |
| `/tmp/kilo/wt_uncapped` | `exp/proven-fixes`, 43 untracked | branch is merged, the untracked files are not classified |
| `/tmp/kilo/wt_texture` | `feat/texture-cache-warming`, clean | 7 commits not pushed |
| `/mnt/nas/Development/turok` | `exp/native-drawstate` | the owner's main tree |

### 7.2 Branches

**Safe to delete** (ancestor of `master`, verified with `git merge-base --is-ancestor`)

| branch | tip | note |
|---|---|---|
| `chore/prune-vendored` | `d0e680f` | also on origin |
| `exp/fog-lut` | `36b1d65` | local is 2 ahead of `origin/exp/fog-lut`, both commits are in master |
| `exp/game-split` | `4bc1ebf` | |
| `exp/proven-fixes` | `fb3830e` | also on origin |
| `exp/synth-core1` | `6715f66` | |
| `fix/audio-adpcm-race` | `941f60d` | |
| `fix/audio-pool-warn` | `465f0d9` | |

**Safe once `perf/o3ds-60fps` is merged to master** (ancestors of `perf/o3ds-60fps` today):
`perf/item01-instr`, `perf/item02-dettick`, `perf/item03-matreg`, `perf/item04-vboretain`,
`perf/item05-texlookup`, `perf/item08-hudcache`, `perf/item22-debris`.

**Needs the owner or the coordinator** (holds commits that are nowhere else)

| branch | tip | ahead of master | note |
|---|---|---|---|
| `exp/actor-share` | `71d9624` | 3 | measurement result, local only |
| `exp/audio-dsp` | `ad4d7aa` | 11 | "hardware proof - music+SFX fully DSP"; relevant to item 32; local only |
| `exp/synth-core1-pre-rebase` | `a944f34` | 9 | backup taken before a rebase; the rebased branch is merged; local only |
| `feat/audio-hw` | moving | 2+ | item 32, active |
| `feat/regional-rom-selection` | `02d663c` | 1 | on origin and upstream |
| `feat/texture-cache-warming` | `2af5f39` | 12 | 7 commits not pushed; verdict "keep off" |
| `fix/gray-world` | `f547291` | 1 | on origin; not merged |
| `humvee-longhunter-boss` | `7365f7d` | 2 | on origin; RE documentation |
| `perf/item10-replay` | `50abfb2` | 30 | items 10 + 26, not in the ledger yet |
| `perf/item13-nearestregion` | `2ea328c` | 8 | parked |
| `perf/item17-small`, `perf/item18-capturelean` | `46da64a`, `9774b11` | 10, 24 | rejected on hardware; delete only after tagging if the code should stay recoverable |
| `perf/instr2`, `perf/item09-matsplit` | `6a76401` | 30 | active |

**Stashes** (owner): `stash@{0}` "gray-world diagnostics WIP" on `exp/fog-lut`; `stash@{1}` WIP on
`remove-gbi`; `stash@{2}` "session work (perf/adaptive/detailcull/vbo/dedup) — recover with: git stash pop".

### 7.3 Untracked entries in `/mnt/nas/Development/turok`

**Safe to remove** (build output, regenerable)

| entry | size | note |
|---|---|---|
| `build_3ds_ctl/`, `build_3ds_dl1/`, `build_3ds_fbtest/`, `build_3ds_heap/`, `build_3ds_hwstub/`, `build_3ds_native/` | 5–21 MB each | 3DS build directories |
| `build_3ds_hw/` | 151 MB | harness build directory |
| `gmon.out` | 25 KB | gprof output |

**The owner decides**

| entry | size | what it appears to be |
|---|---|---|
| `.agents/` | 10 KB | agent skills |
| `.claude/` | 84 KB | review-gate agents, scripts, logs. `.gitignore` says "scripts/hooks/agents are tracked" but no branch tracks them |
| `.githooks/` | 22 KB | pre-commit, post-commit, pre-merge-commit; `tools/install-hooks.sh` (tracked) expects them |
| `PROMPT.md` | 7 KB | agent prompt / session note |
| `HANDOFF_TEXTURE_ROADMAP.md` | 13 KB | a file of the same name is tracked as `docs/HANDOFF_TEXTURE_ROADMAP.md` on master; this may be a stale copy |
| `docs/gbi-free/HANDOFF-NEXT-AGENT.md` | 25 KB | the main tree's `CLAUDE.md` names it as "Current work", yet it is on no branch |
| `assets/` | 426 MB | `assets/music/`, 16 files |
| `build_music/` | 64 MB | 15 `trackNN.dsp` + `CONVERT_REPORT.txt`; DSP-ADPCM conversions (see `exp/audio-dsp`); slow to regenerate |
| `build_sfx/` | 2.8 MB | 228 files, sound-tool output |
| `tools/bin/dspadpcm` | 21 KB | binary encoder used for the conversions |
| `tools/hw_atm.sh`, `tools/hw_shot.sh` | 7 KB each | hardware scripts; on no branch |
| `turok.cfg`, `turok.pak`, `save_backup/` | small | the owner's settings and saves |
| `readme.txt`, `src/123`, `src/PR/README_DEMOS`, `src/PR/relnotes`, `src/X11/`, `src/slatec/` | ≤ 2.1 MB | files from the original source archive (mtime 2026-06-17) |
| `src/PR/biglevel` | 8.6 MB | `file` reports an N64 ROM image; copyrighted data, must stay untracked |
| `turoksnd/` | 31 MB, 676 files | **required by the build.** Tracked on master (commit `d0e680f`); it shows as untracked only because `exp/native-drawstate` predates that commit. Do not remove |

Two facts for the owner: the main tree's branch `exp/native-drawstate` is 58 commits behind `master` and
1 ahead (a revert); and proposed `.gitignore` additions (brief G2) would hide `build_3ds_*/`, `build_music/`,
`build_sfx/`, `gmon.out`, `/turok.cfg`, `/turok.dev.cfg`, `/turok.pak`, `/save_backup/`.

---

## 8. Briefs

Sizes: **haiku** = one function or one file, mechanical; **sonnet** = one file with judgement;
**sonnet+** = sonnet with a coordinator review before merge. Every brief ends with the commit message
carrying the gate outputs. "Δ" is the expected net line change.

### Group G — gates first

**G0 — Port the identity proof.** *sonnet.* Δ +250.
Files: new `tools/verify_identical.sh`; `Makefile.3ds` and `tools/build_port.sh` accept `VERIFY_CFLAGS`.
Change: adapt `/mnt/nas/Development/forsaken/tools/verify_identical.sh`. Build the base ref and the working
tree for host (`GFX=egl release`) and 3DS, with `-D__LINE__=0 -fmacro-prefix-map=$ROOT/=`, compare each
object's instructions, relocations and non-debug data, and the linked binaries' loadable sections.
`VERIFY_CFLAGS` is refused in a release build, like `TUROK_HW_HARNESS`.
Proof: control A, a comment-only edit reports IDENTICAL; control B, changing one constant reports the
object by name. Collision: `Makefile.3ds` is touched by item 32 and the harness overlay; add lines, do not
reflow. Verify: both controls, GATE-HOST.

**G1 — Census with a ratchet.** *haiku.* Δ +120.
Files: new `tools/pristine_census.sh`, `tools/pristine_budget.txt`.
Change: print per file — lines, comment lines, markers (regex of §5.1), `getenv(` sites, keys written by
`turokConfigSave`, references to `gfx_pc|gfx_cc\.cpp`, `file.c:NNN` references. Exit 1 when any number
exceeds the budget file. `--update` lowers the budget, never raises it. `--docs` is added by A1/A4a.
Proof: control — add one `★` to a file and the script fails. Collision: none.

**G2 — Ignore rules and the conventions file.** *haiku.* Δ +130.
Files: `.gitignore`, new `docs/CODE_CONVENTIONS.md` (§1 and §5.2 of this plan), move `GBI_FREE_SPEC.md` →
`docs/`. Do not edit `CLAUDE.md` or `AGENTS.md`. Collision: none.

### Group A — step 1

**A1 — Table-driven config; save player keys only.** *sonnet.* Δ −150.
Files: `port/src/config.c`.
Change: replace the `strcmp` chain and the `fprintf` list with one table (§3.3). Add the `turok.dev.cfg`
read. Writer emits `PLAYER` rows. `DEV` keys in `turok.cfg` are honoured and logged once. No key is
removed in this brief; globals keep their names and defaults.
Proof of safety: a round-trip test in the commit message — load the owner's 66-line file, save, reload:
every `PLAYER` global is unchanged; load a file with every key at a non-default value and print every
global before and after the change (identical).
Verify: GATE-HOST, GATE-ID, GATE-3DS. Appliance: boot only, piggy-backed on the next wave measurement.
Collision: item 32 may add audio keys (rebase is one table row); the harness overlay patches `config.c`
(+26 lines for `TUROK_HW_WARP` / `TUROK_HW_FAKEINPUT`), so the coordinator re-applies it once.

**A2 — Remove the keys nobody reads.** *haiku.* Δ −15.
Files: `config.c`. Keys: `mpflip`, `nativepoint`. Proof: the two greps of §3.1. `fogclamp` goes with D2.
Verify: GATE-HOST, GATE-SYM (two `g_cfg_*` symbols disappear).

**A3 — Retire the settled 3DS native levers.** *sonnet+.* Δ −350.
Files: `config.c`, `port/src/tgfx_c3d.c` (`c3d_plan_stage`, `c3d_plan_build`, `c3d_mat_apply`,
`c3d_mat_wants_fog`, `c3d_tex_upload`, `c3d_native_upload`, `c3d_native_stage_mat`,
`tgfx_c3d_apply_native_draw`), `tgfx_common.c` (announce line).
Keys: the 13 `nat*` / `native*` rows of table R, plus `linlock`.
Change: keep the default arm of each, delete the other. The two shader bools `fogwinv` and `shade_white`
are set once to their constants at shader init; the shader source is not edited here (A3b).
Proof: each key's vault note read and quoted (one line) in the commit message; the default arm is the one
the device has always run.
Verify: GATE-HOST, GATE-SYM, GATE-3DS, GATE-APPLIANCE with device AE 0.
Collision: **items 9, 10 and 25 own these functions.** Item 9's brief lists `g_cfg_nativefog*` and
`g_cfg_natcull` as plan-cache key inputs: after A3 they are constants, so the cache key loses them. Run A3
after items 9, 10, 25 are merged.

**A3b — Remove the two dead shader bools.** *haiku, optional.* Δ −20.
Files: `port/fast3d/shaders/tgfx_native.v.pica`, `tgfx_c3d.c`. Changes the `.shbin`: device AE 0 required.

**A4a — Retire the settled host levers (host-only files).** *sonnet.* Δ −340.
Files: `port/src/tgfx_gl.c`, new `port/src/turok_env.c`, `port/include/turok_env.h`.
Change: delete the 14 A/B levers of §3.2 keeping the default arm; delete the one-investigation logs in
`tgfx_gl.c`; move its surviving env reads into the table.
Proof: GATE-ID byte-identical (the default arm is what the goldens exercise). `tgfx_gl.c` is wrapped in
`#if … !defined(PLATFORM_3DS)`, so GATE-OBJ must show every existing 3DS object identical (the new
`turok_env.c` object is all-defaults on 3DS). Collision: none. No appliance run.

**A4b — Env reads in the shared renderer files.** *sonnet.* Δ −60.
Files: `port/src/tgfx_common.c`, `port/src/turok_gfx.c`.
Change: the same treatment for `TUROK_NATIVE_RANGE`, `_INDEXLOG`, `_DBG`, `_NEARLOG`, `_NODCLEAR`,
`_RESLOG`, `_BOXLOG`, `_FRAMELOG`, `_FRAMEOWN`, `_ONLYMESH`, `TUROK_GBI_NOMIP`, the self-test triggers.
Several of these statics sit inside `tgfx_native_replay` and `turok_native_stage_impl`, which are hot and
compiled into the 3DS binary, so this is not a host-only change.
Verify: GATE-HOST, GATE-ID, GATE-SYM, GATE-3DS, GATE-APPLIANCE.
Collision: items 19 and 10/26 own those two functions. After they merge (stage Q2).

**A5 — Take `getenv` out of the engine.** *sonnet, one engine file per commit.* Δ −250.
Files: `ai.c`, `onscrn.c`, `geometry.c`, `pause.c`, `fx.c`, `sun.c`, `scene.c`, `tengine.c`, `camera.c`,
`introcam.c`, `textload.c`, `romstruc.c`, `loadsave.c`, `audio.c` (engine).
Change: retired names are deleted with their blocks; kept names (`TUROK_WARP`, `TUROK_HUD`, `TUROK_QA_*`,
`TUROK_FXFORCE`, `TUROK_STATEHASH`, `TUROK_MODELOG`, `TUROK_FRONTENDLOG`, `TUROK_MAT_CENSUS`, `TUROK_SAVE`)
become `turokEnv()` reads. All edits stay inside the existing `PLATFORM_PORT` blocks.
Proof: GATE-ID byte-identical; `grep -c 'getenv(' src/PR/tengine/*.c` is 0.
Collision: **this absorbs perf item 29 (GETENV)** — `ai.c` (`TUROK_REGENSTATE`, per call) and `onscrn.c`
(`TUROK_FORCERUN`, per call) are exactly its two sites. Either the coordinator closes item 29 in favour of
the `ai.c` and `onscrn.c` commits of A5, or A5 runs after it. Also: item 15 owns `romstruc.c`, `scene.c`,
`tengine.c`; item 12 `tengine.c`; item 27 `geometry.c`; item 11 `cart.c`. Each A5 commit waits for the
perf item that owns its file.
Appliance: GATE-APPLIANCE once after the `ai.c` + `onscrn.c` + `geometry.c` commits.

**A6 — Retire the seam mask.** *sonnet+.* Δ −300.
Files: `tgfx_common.c`, `turok_gfx.h`, `turok_port.h`, `tgfx_c3d.c`, `tgfx_gl.c`, `config.c`, and the 12
engine files of §4.9; tools that pass `TUROK_NATIVE=all` (`bake_gate.sh`, `bake_check.py` text).
Change and proof: §4.9. Verify: GATE-HOST, GATE-ID, GATE-SYM, GATE-3DS, GATE-APPLIANCE.
Collision: items 15, 27, 12 (engine files), item 19 (`tgfx_common.c`). After those merge.

### Group D — step 2

**D1 — `gfx_opengl.cpp`: delete the Fast3D half.** *sonnet.* Δ −1,150.
Files: `port/fast3d/gfx_opengl.cpp`.
Change: delete the functions of §4.7, their statics and `#include`s; in the table, uncalled slots become
`NULL` (the struct itself shrinks in D4). Collapse `gfx_framebuffers_enabled` branches to the disabled arm.
Proof: host link succeeds with `-Wl,--gc-sections` unchanged; GATE-ID byte-identical; a `nm` diff of the
host binary lists only removed `gfx_opengl_*` symbols.
Collision: none (host only; no perf item touches it). No appliance run.

**D2 — `gfx_citro3d.cpp`: delete the Fast3D record half.** *sonnet+.* Δ −2,400.
Files: `port/fast3d/gfx_citro3d.cpp`, `port/include/turok_trace.h`, `port/fast3d/gfx_3ds.c` (its
`turok_trace.h` include), `config.c` (`bake`, `fogclamp`), `Makefile.3ds` (`-DPD_BAKE_THREAD=1`).
Change: §4.2 — the dead functions and their statics, every `#if PD_DEBUG3DS` and `#ifdef BK_TRACE` block,
the six cross-game `fopen` calls, `bkPortFbSnap`, `<unordered_map>`. Uncalled table slots become `NULL`.
Do **not** touch `DrawCmd`, `NatDraw`, `native_queue_impl`, `replayRange`, `applyCmdState`, the frame
functions' live statements.
Proof: GATE-SYM lists exactly the removed symbols; `MEM frame=` keeps its fields (bake fields print 0).
Verify: GATE-HOST, GATE-SYM, GATE-3DS, GATE-APPLIANCE (timedemo + AE 0), plus `arm-none-eabi-size` delta.
Collision: items 9 and 20 own `NatDraw`, the queue and the `replayRange` call — untouched here, so their
branches rebase cleanly. The harness overlay patches this file (+68 lines): one re-apply.

**D3 — `gfx_citro3d.cpp`: delete the Fast3D replay half and the framebuffer route; slim `DrawCmd`.**
*sonnet+, three commits.* Δ −700.
Commit 1 (trap): the one-shot log of §4.3. Coordinator run shows it silent.
Commit 2: delete `applyCmdState`, `fogLutGet`, `sCurFogOn`, `cmdStateInvalidate`, the non-native tail of
`replayRange`, `renderEyeIndirect`, `fbBlit`, the two `Ensure` functions, `sGameFbTex`, `sPrevSceneTex`,
`sFbTest`, `fbOp`. `replayBottom` only if the owner has decided §10 item 1.
Commit 3: reduce `DrawCmd` to the fields the native and depth-clear paths read.
Verify each: GATE-HOST, GATE-SYM, GATE-3DS, GATE-APPLIANCE (timedemo, AE 0, stereo on and off).
Collision: items 9, 10, 20 must be merged first. `gfx_framebuffers_enabled` leaves
`check_no_fast3d.sh`'s allow-list in D4.

**D4 — Shrink the interface.** *sonnet.* Δ −600.
Files: `port/fast3d/gfx_rendering_api.h`, `gfx_api.h`, `gfx_citro3d.cpp`, `gfx_opengl.cpp`,
`port/src/tgfx_frame.c`, `turok_gfx.c`, `turok_gfx.h`, `tgfx_c3d.c`, `tgfx_gl.c`, `tgfx_common.c`,
`tools/check_no_fast3d.sh`, `Makefile.3ds`, `tools/build_port.sh`; delete `tgfx_cc_stub.cpp`, `gfx_cc.h`,
`gfx_texcache.h`, `gbi_ext.h`.
Change: §4.8. Proof: GATE-SYM; `check_no_fast3d.sh` passes with the 5-function contract and fails on the
control ELF. Verify: GATE-HOST, GATE-ID, GATE-3DS. Appliance: with the D5 batch.
Collision: after D1, D2, D3.

**D5 — Delete the census machinery.** *sonnet+; coordinator sign-off first.* Δ −1,500.
Files: `port/src/tgfx_c3d.c`, `gfx_citro3d.cpp` (`sRefFog*`, `gfx_citro3d_fog_population*`, `sGbDrawLog`),
`config.c` (`nocensus`), `src/PR/tengine/textload.c` :780 (the `g_cfg_nocensus` block).
Change and proof: §4.4. Verify: GATE-HOST, GATE-SYM, GATE-3DS, GATE-APPLIANCE.
Collision: call sites sit inside `tgfx_c3d_apply_native_draw` (items 9, 10), `tgfx_draw_mesh_mvp`
(item 24), `c3d_native_stage_mat` (item 9). After those merge.

**D6 — Delete the native draw probes.** *sonnet+.* Δ −700.
Files: `tgfx_c3d.c`, `gfx_citro3d.cpp`, `turok_gfx.h` (`TGFX3DS_NATF_PROBE_*`), `config.c`.
Change and proof: §4.5. Verify: as D5, AE 0. Collision: `replayRange` (items 9, 10, 20). After those.

**D7 — Self-tests run on request.** *haiku.* Δ +10. Files: `tgfx_c3d.c` (`tgfx_init`), `config.c` (dev key
`selftest`). §4.10. Verify: GATE-3DS; with `selftest 1` the four `[tgfx3ds] …selftest` lines still print.

**D8 — Restore the N64 display-list budget.** *haiku, two commits.* Δ 0 lines, ≈ −3.9 MB `.bss`.
Files: `src/PR/tengine/defs.h`.
Commit 1 (measure, host only, not merged): record the high-water mark of `m_pDLP − display_list` across
all 16 golden scenes and a 2-minute `play_level.sh` session. Expected 0.
Commit 2: `GLIST_LEN` back to `(16384 - LINELIST_LEN)` on the port, with a comment that names
`tools/gbi_census.sh` as the guard.
Verify: GATE-HOST, GATE-ID, GATE-3DS; `arm-none-eabi-size` shows the `.bss` drop; GATE-APPLIANCE
(data addresses move). Collision: none.

**T1 — Retire interpreter-era tools.** *haiku; coordinator marks the list first.* Δ ≈ −1,700. §4.11.

### Group S — step 4 (each: one commit, GATE-OBJ IDENTICAL, GATE-HOST)

**S1 — Split `tgfx_gl.c`.** *sonnet.* Δ +60. §6.4. The pilot: it proves the method on a file no perf item
touches and that is not in the 3DS binary.
**S2 — Split `tgfx_common.c`.** *sonnet.* Δ +50. §6.5. After item 19 and A6.
**S3 — Split `tgfx_c3d.c`.** *sonnet.* Δ +90. §6.2. After D5, D6, A3 and items 9, 10, 20, 24, 25.
**S4 — Split `gfx_citro3d.cpp`.** *sonnet.* Δ +50. §6.3. After D2, D3, D6.
After S2–S4: one GATE-APPLIANCE run. The coordinator re-applies the harness overlay once, here.
**S5 — Retire `port/fast3d/` (optional, owner).** *sonnet.* `git mv` only: window backends and the present
layer move under `port/src/`, vendored `glad/` to `port/third_party/glad/`, Makefile paths follow. GATE-OBJ.

### Group C — step 3 (each: one commit per slice group, GATE-OBJ IDENTICAL, census ratchet)

**C0** — `docs/CODE_CONVENTIONS.md` gets §5.2–5.4; `docs/PRISTINE_VAULT_QUEUE.md` created. *haiku.*
**C1** — `config.c`, `turok_gfx.c`, `turok_main.c`, `os_shim.c`, `input*.c`, `romdata.c`. *sonnet.* Δ −200.
**C2** — `gl/*.inc`, `gfx_opengl.cpp`, `gfx_sdl2.cpp`, `gfx_egl.cpp`, `tgfx_frame.c`. *sonnet ×2.* Δ −350.
**C3** — `turok_gfx.h` and the other `port/include/*.h`. *sonnet.* Δ −300.
**C4** — `c3d/01`–`05`. *sonnet.* Δ −350. **C5** — `c3d/06`–`08`. *sonnet.* Δ −450.
**C6** — `c3d/09`–`12`. *sonnet.* Δ −350. **C7** — `present/*.inc`, `gfx_3ds.c`. *sonnet.* Δ −250.
**C8** — `common/*.inc`, `sys_3ds.c`, `linheap_3ds.c`, `audio_3ds.c`, `net3ds_log.*`. *sonnet.* Δ −200.
**C9** — engine port edits, one file per commit (`onscrn.c`, `geometry.c`, `tengine.c`, `pause.c`, …).
*sonnet.* Δ −300. Only comments inside `PLATFORM_PORT` blocks; original Iguana comments are never touched.
**C10** — `tgfx_native.v.pica` (the `.shbin` md5 must not change), `Makefile.3ds`, tool headers. *haiku.*

### Group R — step 5

**R0** — owner and coordinator review §7. **R1** — §7.0 items 1 and 2 (commit the overlay, tag).
**R2** — removal, by the coordinator, from the "safe" lists only, re-verified on the day.

---

## 9. Interleaving with the perf waves

### 9.1 Who owns what (remaining perf items, symbols re-located at `6a76401`)

| item | owns | pristine briefs that must wait for it |
|---|---|---|
| 9 MATREG-SPLIT (branch exists, no commits yet) | `tgfx_c3d.c`: `C3dNatMat`, `c3d_native_stage_mat`, `c3d_plan_build`, light block of `tgfx_c3d_apply_native_draw`; `gfx_citro3d.cpp`: `NatDraw`, `gfx_citro3d_native_queue`, the `replayRange` call | A3, D3, D5, D6, S3, S4 |
| 10 + 26 (`perf/item10-replay`, unmerged; not in the list of remaining items — coordinator to confirm) | `tgfx_c3d_apply_native_draw`; `tgfx_native_replay` in `tgfx_common.c` | A3, D5, S2, S3 |
| 19 EARLY-BEHIND | `tgfx_common.c` `turok_native_stage_impl` | A6, S2 |
| 20 DYN-DIRECT | `tgfx_c3d.c` `c3d_dyn_submit`; `gfx_citro3d.cpp` `native_queue_impl` | D3, S3, S4 |
| 24 MORPH-INPLACE | `tgfx_c3d.c` `tgfx_mesh_update_verts`, `tgfx_draw_mesh_mvp` | D5, S3 |
| 25 FOGALPHA-LEAN | `tgfx_c3d.c` `c3d_nat_fog_alpha` | A3, S3 |
| 16 PACE | `os_shim.c` pacing block | C1 (`os_shim.c` part) |
| 11 ASSET-WORKER | `cart.c`, new `port/src/asset_worker.{c,h}` | A5 / C9 on `cart.c` |
| 12 SEQ-PRELOAD | `tengine.c` `UpdateSeq` and the sequence load path | A5, A6, C9 on `tengine.c` |
| 15 SIMGATE | `romstruc.c`, `scene.c`, `tengine.c` | A5, A6, C9 on those files |
| 27 IDIV | `geometry.c`, `hash.c` | A5, A6, C9 on `geometry.c` |
| 28 MEMCPY12 | `turok_align.h` | C3 on that header |
| 29 GETENV | `ai.c`, `onscrn.c` | absorbed by A5 (§8) |
| 30 PARTBATCH-DESIGN | analysis; maybe `particle.c` | A6 / C9 on `particle.c` |
| 32 AUDIO-HW (parallel, `feat/audio-hw`) | `audio_3ds.c`, mixer, `turoksnd/`, audio keys in `config.c` | audio keys and `TUROK_AUDIO_*` env stay out of A1–A5; C8 on audio files |

No perf item touches `gfx_opengl.cpp`, `tgfx_gl.c`, `gfx_sdl2.cpp`, `gfx_egl.cpp`, `tgfx_frame.c`,
`turok_gfx.h` or `tools/`.

### 9.2 Schedule

The perf plan re-measures on the appliance after every wave. Pristine batches use those same quiet points,
so each batch gets a clean baseline and no perf branch is cut from a tree that is about to move.

| stage | when | briefs | appliance |
|---|---|---|---|
| **P0** | now, beside Wave 3 | G0, G1, G2, C0, R0, R1 | none |
| **P1** | now, beside Wave 3 (host-only files) | D1, A4a, then S1, then C2 | none (GATE-OBJ shows every 3DS object identical) |
| **Q1** | Wave 3 merged and measured (items 9, 11B, 12, 19, 29) | A1, A2, D2, D7, D8 as one batch | one timedemo + AE 0 + boot; this result is the base Wave 4 is cut from |
| — | Wave 4 runs (10, 11C, 20, 24, 25; leftovers 15, 16, 27, 28) | pristine touches only `tools/` (T1) and docs | — |
| **Q2** | Wave 4 merged and measured; nothing owns the three 3DS renderer files | A3, A4b, D5 (after sign-off), D6, D3 (3 commits), D4, A6 | a timedemo after each of A3, D6, D3; one for A4b + D5 + D4 + A6 |
| **P4** | directly after Q2 | S2, S3, S4 | one confirmatory timedemo; coordinator re-applies the overlay once |
| **P5** | after P4; item 30 (design) can run beside it | C1, C3–C8, C10 (object-identical; C3 skips `turok_align.h` until item 28 is merged) | none |
| **P6** | when 11, 12, 15, 27 are merged | A5, C9 (one engine file per commit) | one timedemo after the `ai.c`/`onscrn.c`/`geometry.c` commits |
| **P7** | last | S5 (if wanted), A3b (if wanted), final census, tag `pristine-1` | AE 0 for A3b |

Rules that keep the two tracks apart:

1. A pristine brief never edits a function a pending perf item owns. If the ownership table is stale,
   the perf item wins and the brief waits.
2. A perf branch that is already cut is rebased by its owner over a merged pristine batch; the batches at
   Q1 are designed to be disjoint hunks so that rebase is automatic.
3. Deletions change link layout. They are batched at Q1 and Q2 so that the layout lottery is paid at a
   measurement point, never in the middle of a wave, and never attributed to a perf item.
4. Item 9 gains from A3 (fewer plan-cache key inputs) but is already in flight, so A3 follows it. If item 9
   has no commits when the coordinator reads this, swapping the order (A3 first) saves item 9 work.
5. Item 32 runs in parallel. Pristine stays out of audio files until it lands.

Size: 40 briefs — 9 haiku, 22 sonnet, 6 sonnet+ (coordinator review before merge), 3 owner/coordinator
actions (R0–R2). Sum of the Δ columns: ≈ −10,600 lines without T1 (≈ −10,300 in `port/`, ≈ −550 in engine
port edits, +500 of new tools and docs, +250 of slice headers), ≈ −12,300 with T1.

---

## 10. Found on the way (not cleanup; each needs a decision)

1. **Bottom-screen rebind buttons appear unreachable.** `options.c` :1189–:1202 brackets the two touch
   buttons with `gfx_citro3d_set_bottom_recording(1/0)`. The flag is copied to `cmd->bottom` only in
   `gfx_citro3d_draw_triangles`, which is never called; `native_queue_impl` zeroes the record. So
   `replayBottom` has nothing to draw. **[inferred from the writers; not observed on a device]** Owner:
   restore through the native 2-D path with a bottom flag, or drop the feature and `replayBottom`.
2. **Turok reads other games' files at boot** (§4.2). Fixed by D2.
3. **Four renderer self-tests run on every player boot** (§4.10). Fixed by D7.
4. **The harness overlay exists only as uncommitted changes in `/tmp`** (§7.0).
5. **`docs/gbi-free/HANDOFF-NEXT-AGENT.md` is untracked** although the main tree's `CLAUDE.md` points to it.
6. **≈ 5.4 MB of 3DS `.bss` serves deleted routes** (§4.6).
7. **The mid-frame depth clear is drawn with the old compatibility shader** (`gfx_citro3d.v.pica`,
   `bindCompatProgram`). After D3 it is that program's only user. Moving the clear to the native program
   would remove a shader and a program switch per frame; that is a behaviour change for the perf track.
8. **`docs/gbi-free/findings/` holds 71 notes that are also in the vault.** Two copies will drift. Owner
   decides which is the source.
9. **Both builds compile with `-w`**, plus `-Wno-implicit-function-declaration -Wno-int-conversion`. No
   warning can ever be seen. Out of scope here; decisive for appendix A.

---

## 10.1 Owner decisions (2026-12-08)

1. **Bottom-screen rebind buttons: restore them.** Re-route the two touch buttons through the native
   2-D path with a bottom-screen flag, then verify on a device. Treat it as a feature fix, not a
   deletion.
2. **Phase 5b offline texture bake: retire it.** Delete the bake/swizzle loader and its tools. The
   HD pack manifest (`docs/RENDER_FEATURES_ROADMAP.md` §4.1) becomes the single offline-texture
   path.
   **Done** on `cleanup/retire-bake`: `tgfx_texbake.c`, `tgfx_meshbake.c` and headers, the `TGFX_SWZ_*`
   upload branch in `tgfx_c3d.c`, the mesh-bake hooks in `geometry.c`, `tools/bake_*`, and the cfg keys
   `bake_textures` / `bake_mesh` / `bake_swz` (now in the retired-key list, one log line per key).
3. **Frame rate becomes a player setting** (locked 30 / 60) once 60 fps is solid. The logic tick
   stays internal (60 = render 60 + logic 30 with interpolation), so `fps` joins the player keys in
   §3.3 and `tick` does not.
4. **The vault is the source of truth for findings.** Delete `docs/gbi-free/findings/` copies and
   keep a short in-repo index of vault note names.

## Appendix A — C++ readiness (observations only; the conversion is not planned here)

Method: every `src/PR/tengine/*.c` (77 files, `coll.c` excluded as in the build) and every `port/src/*.c`
was syntax-checked with `g++ -m32 -x c++ -std=gnu++20 -fsyntax-only -w` and the project's defines.
Result: **2,514 errors in 73 engine files (4 clean); 4 errors in `port/src/`.** The engine total is
dominated by two root causes.

| class | count | root cause and example |
|---|---|---|
| `'ROMAddress' does not name a type` / `has not been declared` / not in scope | 1,597 | `cart.h` :65 is `typedef ROMAddress;` — an implicit-`int` typedef, legal only in old C. One-line fix (`typedef int ROMAddress;`), but it shows the class: implicit `int` anywhere is a hard error in C++. |
| `void*` → function pointer in initialisers | 394 + ≈ 30 | AI/boss dispatch tables initialised with `NULL` defined as `((void*)0)`: `void (*)(CGameObjectInstance*, CBoss*)`. Needs `nullptr` or a typed null. |
| `__builtin_choose_expr` not declared | 159 | a C-only GCC builtin inside a macro; `cart.h` :52–:54 also define types inside `sizeof` and use statement expressions at file scope |
| implicit function declarations | ≈ 80 | `memcpy`, `strcpy`, `getenv`, `free`, `COnScreen__InitFontDraw`, `AI_DoSound`, `CIndexedSet__GetROMAddress*`: called with no prototype in scope. Hidden today by `-Wno-implicit-function-declaration`. |
| struct member not found | 121 | follows from the `ROMAddress` cascade; recount after that fix |
| other `void*` / `char*` → `u8*` conversions | ≈ 25 | allocation results and buffer pointers assigned without a cast |
| `f()` prototypes called with arguments | 2 | `CAttractDemo__UpdatePlay()`, `SortSounds()` declared with empty parentheses |
| alternative tokens as identifiers | 2 | `hsb.c` :108, :128 use a variable named `or` |
| string initialiser one byte too long | 1 | `char[N]` initialised with an N-character literal (no room for the terminator) |
| linkage / exception-specifier conflicts | 2 + 2 | the `qsort` rename in `turok_port.h` collides with `<cstdlib>` |
| `port/src/turok_amixer.c` :220, `turok_amixer_ref.inc` :211 | 2 | `void*` → pointer to an unnamed local struct |

Other things that will hurt, not shown as errors by a syntax check:

- **Tentative definitions.** `Makefile.3ds` says the engine "relies on tentative-definition merging" and
  builds with `-fcommon`. C++ has no tentative definitions: every such global becomes a multiple
  definition at link time.
- **`-fno-short-enums`, `-fwrapv`, `-fno-strict-aliasing`** are load-bearing ("mis-lays every struct with
  an enum field" otherwise). C++ adds enum-to-int strictness on top: implicit `int` → `enum` assignments
  compile in C and fail in C++.
- **Block-scope `extern` declarations**: 334 in engine and port C code, 179 of them in `port/`
  (`{ extern int g_cfg_debug; … }`). Legal in C++, but each one bypasses the header, and any that names a
  C function from a C++ file needs `extern "C"`. Steps 1 and 3 remove many; a `turok_config.h` /
  `turok_env.h` header removes the rest.
- **`extern char *getenv(const char *)` and `extern int fprintf(void*, …)` redeclared by hand** in engine
  files (to avoid `<stdlib.h>` colliding with the engine's `abs` macro). A hand-written `fprintf(void*, …)`
  conflicts with `<cstdio>`. Brief A5 removes the `getenv` ones.
- **K&R definitions**: none found in `port/`. 33 empty-parenthesis prototypes in engine and port headers
  mean "unspecified arguments" in C and "no arguments" in C++.
- **Two translation units already mix languages**: `cart.c` contains `CFastISBuilder::…` member
  definitions under a tool-only `#ifdef`; 25 engine files have `__cplusplus` / `WIN32` blocks. They were
  written for a 1997 C++ compiler and are not compiled today.
- **The engine's own `memset` / `memcpy`** are gated out on 3DS because libctru calls them before `main`.
  In C++ they also collide with the `std::` declarations.
- **Hand-mirrored GBI constants** in `gfx_citro3d.cpp` exist because `PR/ultratypes.h` `u32`/`s32`
  (`unsigned int`) conflict with libctru's (`uint32_t`). The same clash will meet every engine file that
  includes `<3ds.h>` once the engine is C++.
- **The unity `.inc` slices help**: each backend stays one translation unit, so file-local `static` state
  needs no cross-file linkage when the host file is renamed to `.cpp`.
- **Warnings are off** (§10 item 9). Turning on `-Wc++-compat` in the C build, one file at a time, is the
  cheap way to shrink this list before any file is renamed.

---

## Appendix B — how the numbers were made

- Line, comment and marker counts: scripts over the tree at `6a76401`; marker regex in §5.1.
- The analysis scripts were temporary and were deleted after use; this appendix is the record of the
  method, and every brief re-proves its own claim with a gate.
- Reachability: a brace-depth parser extracts every top-level function in 3,406 definitions across
  `port/`, `src/PR/tengine/`, `turoksnd/abi/`; the graph is "identifier appears in the body". Roots as in
  §4.1. It reported 490 unreachable definitions; the engine ones are original Iguana code and are out of
  scope. Known false positives, excluded by hand: libctru entry hooks (`__appInit`,
  `__system_allocateHeaps`), `--wrap` targets (`__wrap_linearAlloc` …), duplicate stubs under `#if`,
  libultra stubs called only from `lib/ultralib`.
- cfg readers: `grep -rnw` per `g_cfg_*` name, minus `config.c`, minus pure `extern` lines.
- env cross-reference: every name against `tools/`, the three root scripts, both Makefiles, and docs.
- Binary facts: `arm-none-eabi-nm --size-sort` and `arm-none-eabi-size` on
  `/tmp/kilo/wt_perf/build_3ds/turok.elf` (built 12:47 the same day).
- Sibling conventions: a read-only survey of the three repositories; paths are quoted in §1.
- C++ check: appendix A. Syntax only; nothing was written into any tree.
- Not done: no device contact, no build in `wt_perf`, no vault writes, no reads of full vault notes
  (titles and search hits only). Line deltas are estimates from the ranges above; D2's and D3's are the
  least certain (± 300 lines each) because comment blocks and statics around dead functions were sized
  by region, not line by line.
