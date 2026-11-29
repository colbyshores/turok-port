---
title: "S7 shadows are only parity-correct with the world on the GBI path — under the native world a section record is replayed in the shadow's place"
type: finding
status: active
created: 2026-11-29
updated: 2026-11-29
source: ralph
confidence: medium
project: turok
tags: [finding, gbi-free, s7, shadows, marker-protocol, ab-parity]
---
# S7 shadows are only parity-correct with the world on the GBI path

## Finding

The S7 (shadow) seam was accepted on the measurement `TUROK_NATIVE=0` vs `TUROK_NATIVE=s7`
(iter 16's row: "S7 isolated @640x480 = 33 px `max_delta 5`; w6000 = 0 px"). That arm leaves the
whole world on the Fast3D/GBI path. **Measured in the mask it will actually ship in, S7 is not
parity-correct:** at warp 8000 it raises the world A/B from `mae 1.14` to `mae 6.99`
(`max_delta 84`), and `--mask s7` alone is still **byte-identical** to the reference (`mae 0.00`,
0 px). So the defect is not the shadow *draw* — it is what the S7 code path does to the rest of
the frame once the world itself is satisfied by native markers.

The added error is one large triangle-ish region (`x` 121..321, `y` 0..323, ~33.9 k px ≈ 11 % of
the frame) filled with a **constant** colour `(184,152,96)` — which is exactly the frame's fog
colour (`fogCol=184,152,96` in the per-draw alpha census). A constant fog-coloured wedge is a
*depth/ordering* symptom (a fully-fogged surface covering the near ground), not a shading one.

`TUROK_NATIVE_IDBUF=1` attributes that region to **native mesh slot 224**, and
`TUROK_NATIVE_ALPHALOG=1` says slot 224 is a **9-triangle world section** (`cc=13 rm=10
fl=0x00000007 tex=62 32x32`) — not the shadow, whose record is 6 indices / `cc=34` / `rm` 23 or
24 / a 16x16 texture. In other words **the marker emitted by `CGeometry__DrawShadow` replayed a
SECTION's staged record.** The stage-list index carried by that tag and the position the record
was staged at do not agree once the world's sections are also staging.

## Evidence

All numbers: `tools/golden_ab.sh`, GFX=egl, 640x480, `TUROK_TICK_FPS=0 TUROK_FPS=0`, frame 120,
scene `w8000` (`TUROK_WARP=8000`).

| arm | diff_pct | max_delta | mae |
|---|---|---|---|
| `s1,s2` (world only) | 77.93 | 28.00 | **1.14** |
| `s1,s2,s6` (world + sky) | 83.77 | 28.00 | 1.50 |
| `s1,s2,s7` (world + shadows) | 82.83 | 84.00 | **6.99** |
| `s6` alone | 20.76 | 15.93 | 0.43 |
| `s7` alone | 0.0000 | 0.00 | **0.00** |

Full world-mask run (`--mask s1,s2,s3,s5,s6,s7`, one binary, both arms) written to
`docs/gbi-free/ab/AB-REPORT.md`: w0 1.23 / w0-nohud 1.27 / w2000 1.65 / w6000 0.67 / tint 0.46 /
fx6000 0.51 / **w8000 7.28**. w8000 is the only scene that regresses, and `TUROK_NATIVE_SHADOWLOG=1`
shows it is also the dense-shadow scene: **16 native shadows/frame, 0 GBI**.

Region/localization detail: `docs/gbi-free/ab/png/w8000-{ref,native,diff}.png` (captured with
`--mask s1,s2,s7 --keep`); a 16x16 block map of `|native-ref|` shows a single connected wedge with
block `mae` 47..71 whose right edge is a vertical line at `x≈321`, everything outside it ≤3.

## Refuted hypotheses (each measured, not argued)

1. **"The native shadow draw itself is wrong."** `--mask s7` alone is byte-identical (0 px), and
   `TUROK_NATIVE_ONLYMESH=<shadow handle>` (shadows native, every section on `gSPDisplayList`) is
   also 0 px. The shadow draw reproduces the interpreter exactly.
2. **"Dropping the shadow's `gSPVertex` desyncs the interpreter's vertex cache."**
   `CGeometry__DrawShadow`'s native arm emits the state DL + tag *without* the shadow's
   `gSPVertex(shadow_vtxs, 4, 0)`, and that vertex load is the only thing that rewrites RSP
   vertex-cache slots 0..3 at that point, so it was the leading theory. Re-emitting it before the
   tag (a one-line change, built and A/B-ed) left w8000 at **mae 6.99 unchanged**. The change was
   reverted — do not re-try it as the fix (it may still be the right thing for a later 3DS
   fallback path, but it is not this bug).
3. **"`TUROK_NATIVE_SKIPMESH=15` proves the shadow draw is innocent."** That probe is **invalid**
   and it briefly sent this turn down the wrong path: mesh handles are creation-order dependent and
   the shadow mesh is created lazily on the FIRST shadow frame, after the resident world meshes, so
   at frame 120 the shadow's handle is ~224, not 15 — `SKIPMESH=15` skipped some *world* mesh.
   Always read the handle from `TUROK_NATIVE_SHADOWLOG=1` **in the same run/frame** as the probe.

## Applies to

- The S7 row of `docs/gbi-free/PROGRESS.md` (its acceptance was measured in a mask that leaves the
  world on the GBI path — a vacuous arm by vault
  `30-architecture/patterns/a-byte-identical-pair-falsifies-nothing-unless-the-arms-render-differently.md`).
- Every seam measured with a *single* seam bit. A seam must be A/B-ed in the mask combination it
  will ship in (`s1,s2,<seam>`), because the interesting failures here are inter-seam.
- Generically for the GBI-removal pattern: the S2 marker protocol (Seam 1 of vault
  `30-architecture/patterns/gbi-interpreter-native-gpu-migration-seams.md`) is only sound while the
  **stage-list index and the tag position stay in lock-step**; any seam that stages from a
  *different call site* than the section tail (S7 stages inside `CGeometry__DrawShadow`) has to prove
  that correspondence, and the instrument for that is a per-stage/per-replay index dump, not a
  pixel diff.

## Implications

- Next instrument to build: dump, per frame, every `tgfx_native_stage*()` return index together
  with the mesh handle it stored, and every `tgfx_native_replay(idx, mesh)` — then diff the two
  sequences between `--mask s1,s2` and `--mask s1,s2,s7` at warp 8000. One run tells whether the
  shadow's record is staged late (or twice), or whether a *section* stages where the shadow's tag
  ends up.
- Working hypothesis for the fix, on current evidence: `CGeometry__DrawShadow` stages its record at
  the position of the *last DL command written*, while the tag is written into a DL that the caller
  later re-orders (the frame's opaque/transparent passes emit some sections twice: `DrawSection`
  takes `draw_transparent_geometry` and can `return` before staging). If confirmed, the shadow's
  staging must move to the tag's position (stage at emit time), or the tag must carry something
  other than a positional index (PD's Seam 1 uses the *instance* as the key —
  `a-per-subject-check-consumed-at-its-first-marker-misreads-a-subject-rendered-twice-per-frame.md`).
- Until then, the S7 bit must not be included in a "world is native" mask: `s1,s2` (with 1.14) is
  the honest world-parity configuration, and the P1 acceptance row stays unticked for this reason
  (in addition to `sun` = S12).
