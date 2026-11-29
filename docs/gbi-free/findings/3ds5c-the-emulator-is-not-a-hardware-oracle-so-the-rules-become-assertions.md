---
title: 3DS-5(c) — the emulator is not a hardware oracle, so the hardware-only rules are boot assertions
type: finding
status: active
created: 2026-11-30
updated: 2026-11-30
source: claude
confidence: high
platforms:
  - 3ds
tags:
  - finding
  - turok
  - gbi-free
  - 3ds
  - pica200
  - testing
related:
  - 30-architecture/patterns/3ds-emulator-masks-real-hardware-bugs.md
  - 10-projects/turok/findings/3ds5b-linear-heap-lock-belongs-to-the-allocator.md
  - 10-projects/turok/findings/3ds5a-native-mvp-is-tf-times-mp-not-a-copy.md
---

# 3DS-5(c) — the emulator is not a hardware oracle, so the hardware-only rules are boot assertions

**Iteration:** 120 · **Seam:** 3DS-5(c) — hardware-vs-emulator · **Verdict:** closed for what can be
closed off-hardware. Two decisions in the native 3DS path exist *because of silicon* and are invisible to
Mandarine; both are now **assertions that run at boot** instead of beliefs, and the rest of the class is a
register of named, device-gated questions rather than a shrug.

## The result, in one line

`turok.cfg debug 1` boot line, measured in Mandarine:

```
[tgfx3ds] hw oracle: blended=1440 discard=1224 cutout=216 NO_DISCARD=0 dedup_rewrites=0 -> PASS
```

1 440 plans are alpha-blended across (render mode × combine × 1-or-2-cycle); 1 224 of them now carry the
zero-coverage discard, 216 are already cutouts, **zero** blended plans lack it, and re-applying a plan
issues **zero** GPU register writes.

## What the emulator cannot falsify, and what to do about it instead

The class has a pattern note (`30-architecture/patterns/3ds-emulator-masks-real-hardware-bugs.md`) with four
prior payments from the sibling port. This seam is the first time the Turok loop *enumerated* the class
before shipping a renderer into it. Two of the rows are decidable on the CPU; the rest are not, and saying
which is which is the deliverable.

**H1 — alpha==0 must be discarded.** On real PICA the `SRC_ALPHA / 1-SRC_ALPHA` blend intermittently
renders alpha==0 fragments **opaque**; the HLE blend always honours alpha 0. This was found on hardware as
the torch-flame "yellow square" and fixed on the Fast3D arm (commit `4510566`,
`port/fast3d/gfx_citro3d.cpp:2616-2633`, HW-confirmed by the user). The native planner had **no** equivalent
rule: `at_ref` was set only for `TGFX_MF_ALPHA_MASK` or the TEX_EDGE cutout modes, so every XLU/CLD/PCL
surface would have gone to silicon with the alpha test **disabled** — the exact bug, reintroduced by a new
code path, six months after it was fixed in the old one. Now `C3dMatPlan.zero_cov` (`port/src/tgfx_c3d.c:1149`)
is set for every blended, non-cutout plan and folds into `at_ref` (`:1150`), applied as
`C3D_AlphaTest(true, GPU_GREATER, 0)` (`:1239`).

Two things make that safe rather than a guess. First, it is a **mathematical no-op** for a correct blend: an
alpha==0 fragment contributes `src*0 + dst*(1-0) = dst`, so discarding it yields the identical pixel — it
cannot harden a soft edge, and it cannot erase anything that was visible. Second, the exclusion the Fast3D
arm carries (`!cmd->modulate`) has **no analogue here yet, and that is a fact about this planner rather than
an omission**: every blended material gets `SRC_ALPHA`/`1-SRC_ALPHA` (`port/src/tgfx_c3d.c:1134`), so the
native arm has no destination-multiply blend for the discard to break. `G_MODULATE_EXT` is not in the
material key at all — `gfx_pc.cpp:1981` reads it from the geometry mode — so the day the native arm learns
modulate it must clear `zero_cov` for those draws. That is written at the field, at the rule, and in the
register, because the failure mode of a future reader is to copy `!modulate` and wonder which id it is.

**H2 — redundant register writes provoke the quirk.** The same hardware behaviour has a second face: it is
*re-issuing identical state* that triggers it, which is why `c3d_mat_apply` shadows the last applied
TEV/blend/depth/cull/alpha state. That shadow is worth nothing if it misses a field, and the emulator cannot
tell you either way — so the selftest **measures** it: apply one plan, then apply it again, and require zero
writes. Two counters (`port/src/tgfx_c3d.c:1170`) exist only so that number is observable; `dedup_rewrites=0`
is the witness that the shadow covers the TEV stage chain *and* all five state blocks.

## The register, and what it decides

`docs/gbi-free/HW_ORACLE.md` is the durable half: every rule the native path relies on that hardware, not
the emulator, adjudicates, each tagged **E** (arithmetic, emulator is a valid oracle), **A** (converted into a
boot assertion) or **H** (device-gated), with the code citation and an explicit **open** status where the code
does not exist yet. H3 (no depth clamp → the viewmodel's mid-frame z-clear has **no** native equivalent) and
H4 (no anisotropic filtering → level 0 only, `C3D_TexInit` not `…Mipmap`) are rows that are *open by
construction*; H5/H6 are inherited and unchanged.

That register is what turns 3DS-6 from "compare some captures" into an ordered question list: H1 first
(transparent surfaces while the frame moves), then H2 (a dense scene over minutes — the Lost City
flicker-then-freeze shape), then H3, then H4.

## The reusable lesson

**A rule that only silicon can falsify still has an assertable half, and finding it is the work.** "The
emulator is not a hardware oracle" is true but useless on its own — it licenses either shipping blind or
refusing to write the code. The usable form is: for each hardware-only rule, ask *is there a CPU-reachable
state that is false exactly when the rule is missing?* Here, yes, twice: the discard is a field on the plan
(sweepable over the whole game in one loop), and the dedup is a write count on the apply path (measurable by
calling it twice). Both now fail a boot line instead of a console. Everything with no such half is not
dropped — it becomes an **H** row with a named device test, so the next session inherits a question instead
of a silence.

This is the same discipline the reviewer applies to the loop itself: a claim's evidence has a class, and
"the emulator agreed" is a *different* class from "the silicon agreed". Conflating them is how the sibling
port shipped four hardware bugs past a green test suite.

## Verified

- 3DS: `make -f Makefile.3ds` green; `build_3ds/turok.3dsx` 1 141 204 B; emu verdict **BOOT_OK**, and the
  new boot line reads `blended=1440 discard=1224 cutout=216 NO_DISCARD=0 dedup_rewrites=0 -> PASS`.
- PC: `TUROK_OUT=/tmp/turok_ralph tools/build_port.sh` green. By construction PC cannot be affected:
  `port/src/tgfx_c3d.c` is `#if defined(PLATFORM_3DS)` and `tgfx_native_draw_supported()` still returns 0, so
  no Fast3D pixel can move.
- Not claimed: that hardware renders correctly. That is 3DS-6, and rows H1–H4 are its question list.
