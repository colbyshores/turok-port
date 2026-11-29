# GBI-Free Ralph — Iteration Ledger

One row per loop iteration, appended automatically by `tools/ralph_gbi_free.sh`. This is the
running audit trail of the autonomous run. Spec state lives in `PROGRESS.md`; full per-turn
transcripts in `loop/iter_NNN.log`; cumulative findings in `GBI_REMOVAL_PLAYBOOK.md`.

| when (UTC) | iter | model | outcome | build | commit | files | step / note |
|---|---|---|---|---|---|---|---|
| 2026-11-28T19:43:09Z | 1 | deepseek-v4.1-flash-th | done | green | d8b9360 | 4 | P0.1 opcode census tool — `tools/section_census.py` (byte-exact RNC/polystream/DL census); sections emit only G_VTX/G_CULLDL/G_TRI1/G_TRI2/G_ENDDL, zero G_MTX; finding published to vault |
| 2026-11-28T20:04:40Z | — | deepseek-v4.1-flash-th | timeout | n/a | — | 0 | (validation run) P0.3 golden captures attempted, exceeded 600s smoke-test timeout, not committed; default timeout is 1200s |
| 2026-11-28T20:38:42Z | 1 | deepseek-v4.1-flash-th | done | n/a | ef27496 | 13 | P0.3 golden captures (9 deterministic scenes + harness) — done — build green |
| 2026-11-28T20:50:04Z | 2 | deepseek-v4.1-flash-th | done | green | e9dc3d3 | 7 | HAL skeleton (Phase 1 step 1) — done — build green [emu:BOOT_OK] |
| 2026-11-28T21:04:49Z | 3 | deepseek-v4.1-flash-th | done | green | a2a75de | 4 | S1 world/model section mesh build — done — build green. [emu:BOOT_OK] |
| 2026-11-28T21:18:56Z | 4 | deepseek-v4.1-flash-th | done | green | a3ef76f | 5 | S2 (section material mapping — enums + `turok_material_from_section` + census; native draw deferred to S3/S4 transform seam) — done — build green [emu:BOOT_OK] |
| 2026-11-28T21:32:27Z | 5 | deepseek-v4.1-flash-th | done | green | c934b14 | 8 | S3/S4 transform seam (game-fed mirror, design 2b) + corrected N64 Mtx decode + gdx-3ds reuse table — done — build green [emu:BOOT_OK] |
| 2026-11-28T21:45:01Z | 6 | deepseek-v4.1-flash-th | blocked | green | 43441b3 | 5 | S2 texture seam (decode→tgfx_tex_create, mat.tex) — done (draw still blocked: needs interpreter-side retained-draw hook per frame-clear ordering) — build green [emu:BOOT_OK] |
| 2026-11-28T22:03:12Z | 7 | deepseek-v4.1-flash-th | done | green | 10b2184 | 9 | S2 native world draw via marker/replay protocol — done — build green [emu:BOOT_OK] |
| 2026-11-28T23:12:47Z | 8 | deepseek-v4.1-flash-th | done | n/a | 56a8deb | 4 | PD reuse table (spec §7 REFERENCE) — done — build green (docs only, no code changed) |
| 2026-11-28T23:30:05Z | 9 | deepseek-v4.1-flash-th | done | green | b131730 | 7 | S4-partial viewport/scissor mirror — done — build green [emu:BOOT_OK] |
| 2026-11-28T23:43:22Z | 10 | deepseek-v4.1-flash-th | done | green | c65ce00 | 6 | PD-revision 1 (Fast3D⇄native shared-GPU-state invalidation — `tgfx_mat_invalidate`/`tgfx_note_pipeline_lost` + interpreter `valid`-flag re-program) — done — build green [emu:BOOT_OK] |
| 2026-11-28T23:48:35Z | 11 | deepseek-v4.1-flash-th | ran | green | f3508a8 | 5 | Still open (unchanged, next candidates): PD-revision 3 (native near-clip for C3D) and PD-revision 4 (free mesh/texture handles on cart-cache eviction). Note: S4-partial's remaining `begin_frame`/`clear`/`end_frame` is explicitly deferred to the C3D native frame/Phase 5; PD-revisions 3/4 are the next headless-doable slices. [emu:BOOT_OK] |
| 2026-11-29T00:02:32Z | 12 | deepseek-v4.1-flash-th | done | green | fbadf03 | 5 | S2 native-draw world fidelity (fog colour unit, texcoord unit chain, dedup shadow) — done — build green [emu:BOOT_OK] |
| 2026-11-29T00:08:11Z | 13 | deepseek-v4.1-flash-th | done | green | 489d8fa | 6 | PD-revision 3 (native near-clip) — done — build green [emu:BOOT_OK] |
| 2026-11-29T00:20:38Z | 14 | deepseek-v4.1-flash-th | done | green | 7c2ee19 | 11 | `ITER 14: PD-revision 4 (mesh/texture handle release on cart-cache eviction) — done — build green` [emu:BOOT_OK] |
| 2026-11-29T00:27:41Z | 15 | deepseek-v4.1-flash-th | ran | green | 84111dd | 5 | P1 combiner fidelity — root-caused the w0 native overlay to the alpha-card mesh family (draw bisect, prologue diagnostics landed) — build green [emu:BOOT_OK] |
| 2026-11-29T00:39:30Z | 16 | deepseek-v4.1-flash-th | ran | green | 70e75f4 | 6 | Next (iter 17): rank meshes with `ONLYMESH` and fix the worst family first (idx 7). [emu:BOOT_OK] |
| 2026-11-29T00:45:32Z | 17 | deepseek-v4.1-flash-th | done | green | f7ad268 | 4 | S2 near-clip consumer (BEHIND skip + attribute-clipping STRADDLE path) — done, and the AE-vs-mae metric correction — build green. [emu:LAUNCH_FAIL] |
| 2026-11-29T00:59:59Z | 18 | deepseek-v4.1-flash-th | done | green | 3c5938b | 8 | combiner fidelity — TEX_EDGE/CVG_X_ALPHA raw-texel rule — done — build green [emu:BOOT_OK] |
| 2026-11-29T01:05:16Z | 19 | deepseek-v4.1-flash-th | done | green | 3bd7989 | 7 | S4-partial frame setup (frame-clear intent + executor contract + GPU-free band self-test) — done — build green [emu:BOOT_OK] |
| 2026-11-29T01:08:52Z | 20 | deepseek-v4.1-flash-th | done | green | 1cacad0 | 4 | S2 marker-bridge draw-order flush — done — build green [emu:BOOT_OK] |
| 2026-11-29T01:14:05Z | 21 | deepseek-v4.1-flash-th | done | green | 1b0e7bf | 6 | combiner fidelity — alpha-coverage rules (TEX_EDGE + alpha-compare) corrected & made live — done — build green [emu:BOOT_OK] |
| 2026-11-29T01:19:41Z | 22 | deepseek-v4.1-flash-th | done | green | ef1b910 | 4 | S2 combiner-fidelity sub-item — texture sampler/LOD parity — done — build green [emu:BOOT_OK] |
| 2026-11-29T01:26:21Z | 23 | deepseek-v4.1-flash-th | done | n/a | 2da910f | 3 | combiner-fidelity — residual localized by block map, fog + lit-solid hypotheses refuted, harness traps documented — done (no code change) — build green |
| 2026-11-29T01:46:37Z | 24 | deepseek-v4.1-flash-th | ran | green | 5b1dd8e | 8 | Next: the near-plane-straddling ground's **clipped depth** must match the interpreter's `GL_DEPTH_CLAMP` path — that decides which pixels the ground owns, and only then is the texture-detail residual measurable. [emu:BOOT_OK] |
| 2026-11-29T01:53:38Z | 25 | deepseek-v4.1-flash-th | ran | green | a1f2998 | 6 | Verification: PC `GFX=egl` build green; 3DS `tools/ralph_emu_check.sh` **BOOT_OK** (reached the game loop, `texOOM=0`); Fast3D path untouched (arm A is `TUROK_NATIVE=0`). Published `docs/gbi-free/findings/near-clip-quad-fan-triangle-list-alignment.md` to the repo **and** the vault (`10-projects/turok/findings/`), appended a playbook section describing the fan/count-invariant rule and the implicit-decl-in-a-test trap, and annotated the PD-revision-3 row + the Combiner-fidelity item in `PROGRESS.md` (still open: the C3D consumer, the straddling-mesh depth vs `GL_DEPTH_CLAMP` question, TRILERP detail). [emu:BOOT_OK] |
