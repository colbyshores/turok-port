---
title: "Progress detail — - [x] A/B parity instrument `tools/golden_ab.sh`: capture the same scene twice from the sa"
project: turok
branch: experimental/gbi-free
date: 2026-11-29
status: reference
confidence: high
tags: [gbi-free, checklist, progress-detail]
---

# Progress detail — - [x] A/B parity instrument `tools/golden_ab.sh`: capture the same scene twice from the same binary (`TUROK_NATIVE=0` = the GBI/Fast3D path, `TUROK_NATIVE=<mask>` = the native path) and report per-scene `diff_pct` / `max_delta` / `mae` + PASS/FAIL vs a threshold, writing `docs/gbi-free/ab/AB-REPORT.md`.

This note preserves, verbatim, the checklist note that was compacted out of
`docs/gbi-free/PROGRESS.md` (archive: `docs/gbi-free/progress-archive/PROGRESS-20261129T051153Z.md`).

- DONE: `tools/golden_ab.sh` captures both arms (scene table read from `tools/golden_capture.sh` so there is one source of truth), forces 8-bit captures (ImageMagick 6 is a Q16 build, so PAE/MAE are normalised x255), uses `compare -metric AE/PAE/MAE` (NOT `convert -compose difference -composite -format '%[max]'`, which does not read the composite), warns when the binary is older than the sources (a stale binary reports "identical" for both arms and looks like a perfect parity result), and exits non-zero when a scene fails the threshold. BASELINE measured 2026-11-28 with the fresh EGL build and `mask=all`: w0 diff_pct=99.98% max_delta=167.69 mae=32.96, w2000 diff_pct=99.05% max_delta=194.00 mae=13.35 — i.e. the native path does NOT yet reproduce the GBI frame; these are the numbers the seams must drive down. Still open: the threshold itself (0.5% / 16) is a default and must be agreed/tightened per seam; per-seam masks (s1, s2, ...) are not yet A/B-ed individually.
