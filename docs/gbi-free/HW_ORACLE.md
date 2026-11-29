# The hardware-oracle register (3DS-5(c))

**Why this file exists.** Mandarine is the only 3DS the loop can run, and it is an HLE emulator: it
implements the *API* contract of libctru/citro3d, not the *silicon*. Everything in this port that is
true only because of how PICA200 or ARM11 behaves is therefore **unfalsifiable where it is written** —
the emulator will render it correctly whether the rule is present or not. The sibling Perfect Dark port
paid for this four separate times, which is why the class has its own pattern note
(`30-architecture/patterns/3ds-emulator-masks-real-hardware-bugs.md`).

So a 3DS claim in this repo is only ever one of three things, and it must say which:

| class | meaning | who can settle it |
|---|---|---|
| **E** | measured in Mandarine; the property is arithmetic/CPU, so the emulator *is* an oracle for it | the emulator (done) |
| **A** | converted into a boot assertion over CPU-reachable state (a plan, an invariant, a write count) | the emulator (done), and the assertion fails on a regression |
| **H** | only real PICA/ARM11 silicon can settle it | a device run — 3DS-6 |

An **H** row is not a defect. It is a row that says *this is why the device leg exists*.

## Register — rules the native path relies on that hardware, not the emulator, decides

| # | rule | why hardware decides it | where it lives | status |
|---|---|---|---|---|
| H1 | **Alpha==0 fragments must be DISCARDED on alpha-blended draws** (alpha test `GREATER 0`) | On real PICA the `SRC_ALPHA / 1-SRC_ALPHA` blend intermittently renders alpha==0 fragments as OPAQUE; HLE always honours alpha 0. Found on hardware as the torch-flame "yellow square" and fixed on the Fast3D arm in commit `4510566` (`port/fast3d/gfx_citro3d.cpp:2616-2633`, HW-confirmed by the user). | `port/src/tgfx_c3d.c:1149` sets `C3dMatPlan.zero_cov`; `port/src/tgfx_c3d.c:1239` applies it | **A** — `tgfx_c3d_hw_selftest` sweeps all 1 440 blended (render-mode × combine × cycle) plans and fails the boot line if any of them lacks the discard (`port/src/tgfx_c3d.c:1363`) |
| H2 | **Identical register state must not be re-issued per draw** | Re-issuing the same TEV/blend/depth/alpha writes is what *provokes* H1's misbehaviour (CLAUDE.md "BILLBOARD/PARTICLE OPACITY BUG — redundant per-draw register-write quirk"); the emulator happily ignores the redundancy. | shadow in `c3d_mat_apply` (`port/src/tgfx_c3d.c:1165`, `:1176`) | **A** — measured, not assumed: the selftest applies one plan twice and requires **0** register writes the second time (`dedup_rewrites=0`) |
| H3 | **No depth clamp**: Turok keeps the first-person weapon on top by clearing the z-buffer mid-frame, which Fast3D drops on desktop GL (fine: `GL_DEPTH_CLAMP`) and must re-issue as a depth-only clear on PICA | PICA hard-clips; the emulator honours the same command, so a *missing* clear is invisible only until it is on a console | Fast3D arm: `gfx_dp_fill_rectangle` → `clear_framebuffer(false,true)` (`port/fast3d/gfx_pc.cpp:3117`); **native arm: NOT BUILT** | **H**, open — the native draw path has no mid-frame z-clear equivalent, so 3DS-3's draw must not be armed for viewmodel draws until it does |
| H4 | **No anisotropic filtering** — minified, oblique surfaces distort without a mip chain + a per-material LOD decision | The PICA's f24 texcoord derivative collapses on tiled surfaces; llvmpipe filters properly | 3DS-4 shipped level 0 only (`port/src/tgfx_c3d.c:596` documents the CPU half) | **H**, open by construction (3DS-4's named gap: `C3D_TexInit`, not `…Mipmap`, while `TGFX_MF_NO_MIP` lives on the material and the sampler on the texture) |
| H5 | **NULL reads are not tolerated** — ARM11 data-aborts on an unmapped access where the emulator returns 0 and continues | This is why every N64 null-tolerance guard exists in this port (`PORT_REGION_BAD`, the bank guards); the emulator *cannot* show a missing guard | game source, `PLATFORM_PORT` guards | **H**, already known-good from the Fast3D-era device runs; no new native-path null surface has been added |
| H6 | **A blocking call that "works" in the emulator may block forever on a console** (`ndspInit` without DSP firmware) | Emulator-specific HLE shortcut | `port/src/audio_3ds.c` (cfg-gated `audio_3ds 0`) | **H**, unchanged by this phase |

## What the register is *for*

Not documentation for its own sake — it decides what 3DS-6 must measure. Concretely, a device run of the
native arm has to answer, in this order:

1. **H1** — do transparent surfaces (torch flames, spider webs, the HUD's overlays) stay transparent while
   the frame is moving? This is the single most likely native-path regression on silicon, and it is
   *unobservable* in every emulator run.
2. **H2** — does a dense scene stay stable over minutes (no flicker-then-freeze)? The quirk's other face is
   GPU command pressure, which is what froze Lost City on hardware while the emulator was clean.
3. **H3** — walk the camera into a wall: does the weapon still draw on top, and does the wall stay solid?
4. **H4** — look down a long floor at a shallow angle: distortion vs the Fast3D arm on the same device.

## Register-keeping rule

When a new native-path claim depends on silicon rather than on an invariant, it gets a row here **in the
same iteration** that adds it, with the citation to the code that implements it. A row whose code path is
missing (like H3 today) stays **H, open** — never silently dropped, because "we did not build it yet" and
"it does not matter" look identical in a summary.
