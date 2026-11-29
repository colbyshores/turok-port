# Spec — `double`→`float` conversion in the Turok N64→3DS port

**Status:** guidance / guardrail. Apply the filters below; do **not** bulk-convert.
**Audience:** whoever (human or Claude) is considering "drop doubles to floats for perf."

---

## Why this spec exists

"Convert `double`→`float` to speed up the 3DS build" is a reflexive optimization that
**usually does not survive scrutiny on an N64 decomp.** This port has **~287 `double`/`f64`
occurrences** — a large surface, so doing it blindly is both high-effort and high-*risk*
(it can silently break the game). This spec is the procedure to decide *which*, if any, are
worth touching.

This port is architecturally identical to the **Perfect Dark 3DS port** (Fast3D N64 decomp →
Citro3D, with a PC-GL reference backend), which ran exactly this analysis. Its empirical
result: **~50 doubles, 0 worth converting.** Expect the same shape here. Cross-reference:
`perfect_dark/CLAUDE.md` §24.3 (the double-precision audit) and §31 (where the perf actually is).

---

## The core rule

A `double` is worth converting **only if it passes BOTH filters:**

> **SAFE** (narrowing won't change game behavior) **AND USEFUL** (it's measurably faster).

On an N64 decomp these two sets **rarely overlap** — the doubles that are hot enough to matter
are almost always in the deterministic sim code, where you mustn't touch them; and the doubles
you *can* safely touch are cold. The whole job is finding the (usually empty) intersection.

---

## Filter 1 — SAFE: will narrowing it change behavior?

`float` has ~7 decimal digits; `double` has ~15–16. Narrowing **changes the rounding** of
whatever it computes. Whether that's safe depends entirely on **where the value lives:**

- **`src/` (the decompiled game) → UNSAFE. Default: do not convert.**
  This is *shared, deterministic* code. N64 games run a fixed-timestep simulation; physics,
  collision, movement, projectiles, AI, RNG-adjacent math, and any demo/replay/savegame path
  assume *exact, reproducible* arithmetic. Narrow a double here and the 3DS computes a hair
  differently than the original **and** than the PC-reference build → **sim fork**: clip
  through a wall, AI diverges, a recorded demo desyncs, a savegame mismatches. It is also a
  change to *shared* code (it affects the PC build too) — a backend optimization must not edit
  the shared game.

- **`port/` (platform/backend code) → SAFE** *only if* the value never flows back into game
  state (HUD/display counters, timing readouts, log values). If a `port/` double feeds a
  matrix/vertex/position the sim reads back, treat it as `src/`.

- **Intentional-precision sites → UNSAFE even if they look isolated.** If the original code
  deliberately used `double`/`f64` (large world coordinates, collision math, values accumulated
  over many frames), that choice was load-bearing. (In PD, `collision.c`'s `f64`s were exactly
  this — narrowing them forks collision results.)

**Test, per candidate:** *does this value flow into game state, collision, physics, camera math
the sim reads back, or anything a demo/savegame reproduces?* If yes → **unsafe, skip.**

---

## Filter 2 — USEFUL: is it hot enough to matter, on this hardware?

The 3DS ARM11 does double in **hardware** (VFPv2; the build uses `-mfpu=vfp`), but double ops
cost **more cycles than single**. So `float` is faster — **only if the math runs thousands of
times per frame.** A double evaluated *once per frame* (a counter, a HUD value, a per-frame
timing) saves nanoseconds against a 16–40 ms frame — unmeasurable.

- **`printf`/`sprintf` `%f` promotions are MANDATORY and cold.** C varargs *require* the
  float→double widening at every `%f`; you cannot stop it, and it lives in logging. **Ignore
  them entirely** — they'll dominate any naive grep/`-Wdouble-promotion` count but are neither
  fixable nor hot.
- **Cosmetic / once-per-frame doubles → safe but useless.** Converting buys ~0.
- **Only a double inside a per-frame hot loop** (per-vertex, per-object, per-collision-test) is
  *useful* — and those are almost always in `src/` sim code, i.e. **unsafe** (Filter 1).

---

## MEASURE FIRST — mandatory before changing anything

1. **Build with `-Wdouble-promotion`.** This flags *every* site where a double actually enters
   a computation — the authoritative list, far better than grepping for `double`/`f64`.
   Categorize each hit: `mandatory-printf` / `intentional-precision` / `cosmetic` / `hot-sim`.
   (PD: of ~46 warnings, ~30 printf, ~11 intentional collision, rest cosmetic → **0 actionable**.)

2. **Profile the frame before assuming FP is the problem.** On a Fast3D decomp the wall is
   almost never FP precision — it is the **CPU re-walking the GBI display list every frame**
   (PD measured the `interp` cost as **~61% GBI dispatch + ~35% triangle setup**, with the
   per-vertex transform only ~5% and FP-precision a rounding error in that budget). The fastest
   CPU-bound-vs-not check: bracket the frame and see if present/GPU-wait is ~0 (CPU-bound). If
   FP is not a measured hotspot, `double`→`float` is **pure risk for zero gain — stop here.**

---

## Validation — if you DO convert something

You have a **PC-GL reference backend** (`gfx_opengl`/`gfx_sdl2`) that shares the game code. Use
it. Any conversion in or near shared code must be proven output-equivalent:

- Build the PC reference **with** the change and diff its render against the unmodified
  reference — the "**pixel diff at or below the same-build animation-noise floor**" technique
  (run the unmodified build twice to establish the noise floor first).
- For anything that touches sim state, run **deterministic checks**: demo playback / replay
  must not desync; a savegame round-trip must match.
- **If you cannot prove equivalence, revert it.** A few hundred microseconds is never worth a
  silent gameplay/physics divergence.

---

## Decision procedure (per candidate)

1. In `src/`, or feeds sim / collision / physics / camera-read-back / demo / savegame state?
   → **UNSAFE → skip.**
2. A `printf`/`sprintf` `%f`? → **mandatory → skip.**
3. Cold / once-per-frame / cosmetic? → safe but **useless → skip.**
4. Survived 1–3 **AND** the profile says FP is genuinely hot at this site?
   → convert, then **validate output-identical on the PC-GL reference + deterministic checks.**
5. Can't prove equivalence? → **revert.**

**Expected outcome: very few — possibly zero — candidates survive all five steps. That is the
correct result, not a failure.** The honest prior from the sibling PD port is zero. Treat
"convert doubles to floats" as **disproven-until-measured**, and put the effort where the
profile actually points (on this engine family, that's the shared `gfx_pc` GBI walk — a
cross-port decision, not a quick FP narrowing).
