---
title: "Reference maturity — what ../perfect_dark is, and is not, for the 3DS port"
project: turok
branch: experimental/gbi-free
date: 2026-11-29
status: finding
confidence: high
tags: [gbi-free, reference, perfect-dark, methodology, crib-and-adapt]
related:
  - "[3ds-render-stub-prof-instrument](3ds-render-stub-prof-instrument.md)"
---

# PD's C3D renderer is very far along — and still work in progress

Stated here because it is easy to over-claim, and the over-claim would mislead the ralph (and a
future reader) about how much of the 3DS port is a copy job versus a design job.

## The facts

* `../perfect_dark`'s C3D native renderer (`../perfect_dark/port/src/pdgfx_c3d.cpp`, 610 KB, plus
  `../perfect_dark/port/include/pdgfx.h`) is **very very far along, but NOT finished.** It is a live, in-flight
  effort with its own TODOs and mechanisms that are still being settled.
* Its **vault documentation** is the durable part: the findings at
  `10-projects/perfect-dark/findings/` and the patterns at `30-architecture/patterns/` carry the
  *reasoning* and the *traps*, and they are written to be transferable (a concrete example the 3DS
  port leans on: `30-architecture/patterns/citro3d-display-list-stereo-replay-non-fast3d.md`).
* Its **code** is the *shape*: which C3D calls to use, in what order, and the structure that a
  working renderer needs.

## How to use it

1. **Shape reference, not authority.** Borrow the approach and the call sequence; do not assume a
   mechanism is settled, and do not assume the file will look the same tomorrow.
2. **Turok's measurements win.** PD solves **PD's** microcode (F3DEX2 decomp). Turok is the
   original Iguana source: **F3DEX 1.x No-Nearclipping** via the Banjo-derived Fast3D. Where PD's
   approach and Turok's own measurements disagree, follow Turok's measurements — the PC leg has
   already established Turok-specific semantics: the material key, the combiner/`cn` rules, the
   live `geometry_mode & G_FOG` gating, and the near-plane straddle census.
3. **The vault patterns transfer; the code does not transfer verbatim.** Cite the pattern for the
   reasoning and the PD file:line for the shape.
4. **A divergence is not an error in their note.** If PD's approach does not fit Turok, write the
   Turok-local finding *alongside* it (never over their note) and say why the microcode differs.

## Why this is worth writing down

The 3DS port is the remaining deliverable and it is tempting to describe it as "port PD's
renderer". That is wrong in a way that costs time: the port is *informed by* a very advanced
reference, but the reference is moving, and the target microcode is not the same. The honest
framing — crib the shape, verify every mechanism on Turok, treat the vault as the durable
knowledge — is what made the PC leg fast without making it wrong.
